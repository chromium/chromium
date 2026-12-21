// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://contextual-tasks/top_toolbar.js';
import 'chrome://contextual-tasks/sources_menu.js';

import {ToolbarBrowserProxyImpl} from 'chrome://contextual-tasks/contextual_tasks_toolbar_browser_proxy.js';
import type {ContextualTasksFaviconGroupElement} from 'chrome://contextual-tasks/favicon_group.js';
import type {ProfileTooltipElement} from 'chrome://contextual-tasks/profile_tooltip.js';
import type {TopToolbarElement} from 'chrome://contextual-tasks/top_toolbar.js';
import type {CrIconElement} from 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import type {CrIconButtonElement} from 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import {MockTimer} from 'chrome://webui-test/mock_timer.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {assertHTMLElement, setupTestHandler} from './contextual_tasks_test_utils.js';
import {TestToolbarBrowserProxy} from './test_contextual_tasks_browser_proxy.js';

// clang-format off
// <if expr="not is_android">
import {LhsChipIdentifier, PermissionChipTheme} from 'chrome://contextual-tasks/toolbar_ui_api_data_model.mojom-webui.js';
import type {PermissionDashboardElement} from 'chrome://resources/webui_toolbar_shared/permission_dashboard.js';

import {createFakePermissionChip as createFakeChip} from './test_contextual_tasks_browser_proxy.js';
import type {TestContextualTasksToolbarUiService} from './test_contextual_tasks_browser_proxy.js';
// </if>
// clang-format on

suite('TopToolbarTest', () => {
  let topToolbar: TopToolbarElement;
  let toolbarProxy: TestToolbarBrowserProxy;

  // Ignore OS-level window blur/resize events (e.g. from parallel browser_tests
  // windows stealing focus or asynchronous host window layout) so open menus do
  // not close mid-test. Synthetic events (`!e.isTrusted`) dispatched by focus
  // loss tests still propagate normally.
  function stopTrustedWindowEvent(e: Event) {
    if (e.isTrusted) {
      e.stopImmediatePropagation();
    }
  }

  suiteSetup(() => {
    window.addEventListener('blur', stopTrustedWindowEvent, true);
    window.addEventListener('resize', stopTrustedWindowEvent, true);
  });

  suiteTeardown(() => {
    window.removeEventListener('blur', stopTrustedWindowEvent, true);
    window.removeEventListener('resize', stopTrustedWindowEvent, true);
  });

  setup(() => {
    setupTestHandler('chrome://webui-test/contextual_tasks/test.html');
    toolbarProxy = new TestToolbarBrowserProxy();
    ToolbarBrowserProxyImpl.setInstance(toolbarProxy);
    loadTimeData.overrideValues({
      contextManagementInComposeboxEnabled: false,
      contextualTasksDogfoodFeedbackEnabled: false,
      contextualTasksEnableSpatialModelToolbarLayout: false,
      contextualTasksEnableSpatialModelToolbarLayoutNewThreadInOverflow: false,
      contextualTasksUnboundedMenuEnabled: false,
      contextualTasksSidePanelRearchitectureEnabled: false,
    });
  });

  test('updates contextInfos when onContextUpdated fires', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    topToolbar = document.createElement('top-toolbar');
    document.body.appendChild(topToolbar);
    await microtasksFinished();

    toolbarProxy.callbackRouterRemote.onContextUpdated([{
      tab: {
        url: 'https://example.com',
        title: 'Example',
        tabId: 1,
        hasChromeTabData: false,
      },
    }]);
    await microtasksFinished();

    assertEquals(1, topToolbar.contextInfos.length);
    assertEquals('Example', topToolbar.contextInfos[0]!.tab!.title);
  });

  test(
      'updates expand button visibility when setExpandButtonEnabled fires',
      async () => {
        loadTimeData.overrideValues({expandButtonEnabled: false});
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        topToolbar = document.createElement('top-toolbar');
        document.body.appendChild(topToolbar);
        await microtasksFinished();

        assertFalse(
            !!topToolbar.shadowRoot.querySelector('#openInNewTabButton'));

        toolbarProxy.callbackRouterRemote.setExpandButtonEnabled(true);
        await microtasksFinished();

        assertTrue(
            !!topToolbar.shadowRoot.querySelector('#openInNewTabButton'));

        toolbarProxy.callbackRouterRemote.setExpandButtonEnabled(false);
        await microtasksFinished();

        assertFalse(
            !!topToolbar.shadowRoot.querySelector('#openInNewTabButton'));
      });

  (loadTimeData.getBoolean('isSmallDeviceFormFactor') ?
       suite.skip :
       suite)('Expand button enabled', () => {
    setup(async () => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;

      loadTimeData.overrideValues({expandButtonEnabled: true});

      topToolbar = document.createElement('top-toolbar');
      document.body.appendChild(topToolbar);
      await microtasksFinished();
    });

    test('shows correct logo', () => {
      // <if expr="_google_chrome">
      const logo = topToolbar.shadowRoot.querySelector<HTMLImageElement>(
          '.top-toolbar-logo');
      assertHTMLElement(logo);
      assertEquals(
          logo.src,
          'chrome://resources/cr_components/searchbox/icons/google_g_gradient.svg');
      // </if>
      // <if expr="not _google_chrome">
      const lightLogo = topToolbar.shadowRoot.querySelector<HTMLImageElement>(
          '.chrome-logo-light');
      assertHTMLElement(lightLogo);
      assertEquals(
          lightLogo.src,
          'chrome://resources/cr_components/searchbox/icons/chrome_product_cr23.svg');
      const darkLogo = topToolbar.shadowRoot.querySelector<HTMLImageElement>(
          '.chrome-logo-dark');
      assertHTMLElement(darkLogo);
      assertEquals(
          darkLogo.src, 'chrome://resources/images/chrome_logo_dark.svg');
      // </if>
    });

    test('handles new thread button click', async () => {
      const newThreadButton = topToolbar.$.newThreadButton;
      assertTrue(!!newThreadButton);
      const newThreadEvent = eventToPromise('new-thread-click', topToolbar);
      newThreadButton.click();
      await newThreadEvent;
    });

    test('handles thread history button click', async () => {
      topToolbar.isAiPage = true;
      await microtasksFinished();

      const historyButton = topToolbar.$.threadHistoryButton;
      assertTrue(!!historyButton);
      historyButton.click();
      await toolbarProxy.handler.whenCalled('showThreadHistory');
    });

    test('hides thread history button on SRP', async () => {
      const historyButton = topToolbar.$.threadHistoryButton;
      assertTrue(!!historyButton);

      topToolbar.isAiPage = false;
      await microtasksFinished();
      assertTrue(historyButton.hidden);

      topToolbar.isAiPage = true;
      await microtasksFinished();
      assertFalse(historyButton.hidden);
    });

    test('history button visibility with eligibility and signin', async () => {
      const historyButton = topToolbar.$.threadHistoryButton;
      assertTrue(!!historyButton);

      topToolbar.isAiPage = true;

      // Case 1: Signed In -> Visible
      topToolbar.isUserSignedIn = true;
      await microtasksFinished();
      assertFalse(historyButton.hidden);

      // Case 2: Signed Out -> Hidden
      topToolbar.isUserSignedIn = false;
      await microtasksFinished();
      assertTrue(historyButton.hidden);
    });

    test('handles close button click', async () => {
      const closeButton = topToolbar.$.closeButton;
      assertTrue(!!closeButton);
      closeButton.click();
      await toolbarProxy.handler.whenCalled('closeSidePanel');
    });

    test('toggles sources button visibility', async () => {
      const sourcesButton =
          topToolbar.shadowRoot
              .querySelector<ContextualTasksFaviconGroupElement>('#sources');
      assertTrue(!!sourcesButton);

      // Initially, there are no attached tabs, so the sources button should be
      // hidden and contain no items.
      assertTrue(sourcesButton.hidden);
      assertFalse(!!sourcesButton.shadowRoot.querySelector('.favicon-item'));

      topToolbar.contextInfos = [{
        tab: {
          title: 'Tab 1',
          url: 'https://example.com',
          hasChromeTabData: false,
          tabId: 1,
        },
      }];
      await microtasksFinished();

      // After attaching a tab, the sources button should be visible and contain
      // items.
      assertFalse(sourcesButton.hidden);
      assertTrue(!!sourcesButton.shadowRoot.querySelector('.favicon-item'));
    });


    test('handles tab sources menu interactions', async () => {
      const tab = {
        title: 'Sample Tab',
        url: 'https://example/sample.html',
        hasChromeTabData: false,
        tabId: 1,
      };
      topToolbar.contextInfos = [{tab: tab}];
      await microtasksFinished();

      const sourcesButton =
          topToolbar.shadowRoot.querySelector<HTMLElement>('#sources');
      assertTrue(!!sourcesButton);
      sourcesButton.click();
      await microtasksFinished();

      const sourcesMenuElement = topToolbar.$.sourcesMenu.get();
      const crActionMenu =
          sourcesMenuElement.shadowRoot.querySelector('cr-action-menu');
      assertTrue(!!crActionMenu);
      assertTrue(crActionMenu.open);

      const headers = sourcesMenuElement.shadowRoot.querySelectorAll('.header');
      assertEquals(1, headers.length);

      // Click the first tab item.
      const tabItem = sourcesMenuElement.shadowRoot.querySelector<HTMLElement>(
          'cr-url-list-item.dropdown-item');
      assertTrue(!!tabItem);
      tabItem.click();

      const [tabId, url] =
          await toolbarProxy.handler.whenCalled('onTabClickedFromSourcesMenu');
      assertEquals(1, tabId);
      assertDeepEquals(url, tab.url);
    });

    test('handles file sources menu interactions', async () => {
      const file = {
        title: 'Sample Document',
        url: 'https://example/sample.pdf',
      };
      topToolbar.contextInfos = [{file: file}];
      await microtasksFinished();

      const sourcesButton =
          topToolbar.shadowRoot.querySelector<HTMLElement>('#sources');
      assertTrue(!!sourcesButton);
      sourcesButton.click();
      await microtasksFinished();

      const sourcesMenuElement = topToolbar.$.sourcesMenu.get();
      const crActionMenu =
          sourcesMenuElement.shadowRoot.querySelector('cr-action-menu');
      assertTrue(!!crActionMenu);
      assertTrue(crActionMenu.open);

      const headers = sourcesMenuElement.shadowRoot.querySelectorAll('.header');
      assertEquals(1, headers.length);

      // Click the first file item.
      const fileItem = sourcesMenuElement.shadowRoot.querySelector<HTMLElement>(
          'cr-url-list-item.dropdown-item');
      assertTrue(!!fileItem);
      fileItem.click();

      const url =
          await toolbarProxy.handler.whenCalled('onFileClickedFromSourcesMenu');
      assertDeepEquals(url, file.url);
    });

    test('handles image sources menu interactions', async () => {
      const image = {
        title: 'Test Image',
        url: 'https://www.example.com/example.jpeg',
      };
      topToolbar.contextInfos = [{image: image}];
      await microtasksFinished();

      const sourcesButton =
          topToolbar.shadowRoot.querySelector<HTMLElement>('#sources');
      assertTrue(!!sourcesButton);
      sourcesButton.click();
      await microtasksFinished();

      const sourcesMenuElement = topToolbar.$.sourcesMenu.get();

      const crActionMenu =
          sourcesMenuElement.shadowRoot.querySelector('cr-action-menu');
      assertTrue(!!crActionMenu);
      assertTrue(crActionMenu.open);

      const headers = sourcesMenuElement.shadowRoot.querySelectorAll('.header');
      assertEquals(1, headers.length);

      // Click the first image item.
      const imageItem =
          sourcesMenuElement.shadowRoot.querySelector<HTMLElement>(
              'cr-url-list-item.dropdown-item');
      assertTrue(!!imageItem);
      imageItem.click();

      const url = await toolbarProxy.handler.whenCalled(
          'onImageClickedFromSourcesMenu');
      assertDeepEquals(url, image.url);
    });

    test('handles open in new tab click', async () => {
      topToolbar.enableOpenInNewTabButton = true;
      await microtasksFinished();

      const openInNewTabButton =
          topToolbar.shadowRoot.querySelector<CrIconButtonElement>(
              '#openInNewTabButton');
      assertTrue(!!openInNewTabButton);
      assertFalse(openInNewTabButton.disabled);
      openInNewTabButton.click();
      await toolbarProxy.handler.whenCalled('moveTaskUiToNewTab');

      topToolbar.enableOpenInNewTabButton = false;
      await microtasksFinished();
      assertTrue(openInNewTabButton.disabled);
      toolbarProxy.handler.reset();
      openInNewTabButton.click();
      assertEquals(0, toolbarProxy.handler.getCallCount('moveTaskUiToNewTab'));
    });

    test('shows 3 tab icons without number for 3 tabs', async () => {
      const sourcesButton =
          topToolbar.shadowRoot
              .querySelector<ContextualTasksFaviconGroupElement>('#sources');
      assertTrue(!!sourcesButton);

      topToolbar.contextInfos = [
        {
          tab: {
            title: 'Tab 1',
            url: 'https://example.com/1',
            hasChromeTabData: false,
            tabId: 1,
          },
        },
        {
          tab: {
            title: 'Tab 2',
            url: 'https://example.com/2',
            hasChromeTabData: false,
            tabId: 2,
          },
        },
        {
          tab: {
            title: 'Tab 3',
            url: 'https://example.com/3',
            hasChromeTabData: false,
            tabId: 3,
          },
        },
      ];
      await microtasksFinished();

      const faviconItems =
          sourcesButton.shadowRoot.querySelectorAll('.favicon-item');
      assertEquals(faviconItems.length, 3);
      assertFalse(!!sourcesButton.shadowRoot.querySelector('.more-items'));
    });

    test('shows 3 tab icons with number for 4 tabs', async () => {
      const sourcesButton =
          topToolbar.shadowRoot
              .querySelector<ContextualTasksFaviconGroupElement>('#sources');
      assertTrue(!!sourcesButton);

      topToolbar.contextInfos = [
        {
          tab: {
            title: 'Tab 1',
            url: 'https://example.com/1',
            hasChromeTabData: false,
            tabId: 1,
          },
        },
        {
          tab: {
            title: 'Tab 2',
            url: 'https://example.com/2',
            hasChromeTabData: false,
            tabId: 2,
          },
        },
        {
          tab: {
            title: 'Tab 3',
            url: 'https://example.com/3',
            hasChromeTabData: false,
            tabId: 3,
          },
        },
        {
          tab: {
            title: 'Tab 4',
            url: 'https://example.com/4',
            hasChromeTabData: false,
            tabId: 4,
          },
        },
      ];
      await microtasksFinished();

      const faviconItems = sourcesButton.shadowRoot.querySelectorAll(
          '.favicon-item:not(#more-items)');
      assertEquals(faviconItems.length, 3);
      const moreItems =
          sourcesButton.shadowRoot.querySelector<HTMLElement>('#more-items');
      assertTrue(!!moreItems);
    });

    test(
        'logo click does not trigger page info when flag disabled',
        async () => {
          const metrics = fakeMetricsPrivate();
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          loadTimeData.overrideValues({
            contextualTasksSidePanelRearchitectureEnabled: false,
          });
          topToolbar = document.createElement('top-toolbar');
          document.body.appendChild(topToolbar);
          await microtasksFinished();

          const logo = topToolbar.shadowRoot.querySelector<HTMLElement>(
              '.top-toolbar-logo-button');
          assertHTMLElement(logo);
          assertFalse(logo.classList.contains('clickable'));
          assertEquals('', logo.title);
          assertEquals(null, logo.getAttribute('aria-label'));

          logo.click();
          assertEquals(
              0, toolbarProxy.handler.getCallCount('showPageInfoBubble'));
          assertEquals(
              0,
              metrics.count('ContextualTasks.WebUI.UserAction.OpenPageInfo'));
        });

    test(
        'logo button has hover tooltip and accessible name when flag enabled',
        async () => {
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          loadTimeData.overrideValues({
            contextualTasksSidePanelRearchitectureEnabled: true,
          });
          topToolbar = document.createElement('top-toolbar');
          document.body.appendChild(topToolbar);
          await microtasksFinished();

          const logo = topToolbar.shadowRoot.querySelector<HTMLElement>(
              '.top-toolbar-logo-button');
          assertHTMLElement(logo);
          assertEquals('View site information', logo.title);
          assertEquals(
              'View site information', logo.getAttribute('aria-label'));
        });

    test(
        'logo pointer click triggers page info when flag enabled', async () => {
          const metrics = fakeMetricsPrivate();
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          loadTimeData.overrideValues({
            contextualTasksSidePanelRearchitectureEnabled: true,
          });
          topToolbar = document.createElement('top-toolbar');
          document.body.appendChild(topToolbar);
          await microtasksFinished();

          const logo = topToolbar.shadowRoot.querySelector<HTMLElement>(
              '.top-toolbar-logo-button');
          assertHTMLElement(logo);
          assertTrue(logo.classList.contains('clickable'));

          logo.dispatchEvent(new PointerEvent('click', {pointerType: 'mouse'}));
          const isPointer =
              await toolbarProxy.handler.whenCalled('showPageInfoBubble');
          assertTrue(isPointer);
          assertEquals(
              2,
              metrics.count('ContextualTasks.WebUI.UserAction.OpenPageInfo'));
          assertEquals(
              1,
              metrics.count(
                  'ContextualTasks.WebUI.UserAction.OpenPageInfo', true));
        });

    test('logo enter key triggers page info when flag enabled', async () => {
      const metrics = fakeMetricsPrivate();
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      loadTimeData.overrideValues({
        contextualTasksSidePanelRearchitectureEnabled: true,
      });
      topToolbar = document.createElement('top-toolbar');
      document.body.appendChild(topToolbar);
      await microtasksFinished();

      const logo = topToolbar.shadowRoot.querySelector<HTMLElement>(
          '.top-toolbar-logo-button');
      assertHTMLElement(logo);

      logo.dispatchEvent(new KeyboardEvent('keydown', {key: 'Enter'}));
      const isPointer =
          await toolbarProxy.handler.whenCalled('showPageInfoBubble');
      assertFalse(isPointer);
      assertEquals(
          2, metrics.count('ContextualTasks.WebUI.UserAction.OpenPageInfo'));
    });

    test('logo space key triggers page info when flag enabled', async () => {
      const metrics = fakeMetricsPrivate();
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      loadTimeData.overrideValues({
        contextualTasksSidePanelRearchitectureEnabled: true,
      });
      topToolbar = document.createElement('top-toolbar');
      document.body.appendChild(topToolbar);
      await microtasksFinished();

      const logo = topToolbar.shadowRoot.querySelector<HTMLElement>(
          '.top-toolbar-logo-button');
      assertHTMLElement(logo);

      logo.dispatchEvent(new KeyboardEvent('keydown', {key: ' '}));
      logo.dispatchEvent(new KeyboardEvent('keyup', {key: ' '}));
      const isPointer =
          await toolbarProxy.handler.whenCalled('showPageInfoBubble');
      assertFalse(isPointer);
      assertEquals(
          2, metrics.count('ContextualTasks.WebUI.UserAction.OpenPageInfo'));
    });

    test(
        'logo pointerdown triggers onLogoPointerDown when flag enabled',
        async () => {
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          loadTimeData.overrideValues({
            contextualTasksSidePanelRearchitectureEnabled: true,
          });
          topToolbar = document.createElement('top-toolbar');
          document.body.appendChild(topToolbar);
          await microtasksFinished();

          const logo = topToolbar.shadowRoot.querySelector<HTMLElement>(
              '.top-toolbar-logo-button');
          assertHTMLElement(logo);

          logo.dispatchEvent(new PointerEvent('pointerdown'));
          await toolbarProxy.handler.whenCalled('onLogoPointerDown');
        });

    test(
        'logo pointerdown does not trigger onLogoPointerDown when flag ' +
            'disabled',
        async () => {
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          loadTimeData.overrideValues({
            contextualTasksSidePanelRearchitectureEnabled: false,
          });
          topToolbar = document.createElement('top-toolbar');
          document.body.appendChild(topToolbar);
          await microtasksFinished();

          const logo = topToolbar.shadowRoot.querySelector<HTMLElement>(
              '.top-toolbar-logo-button');
          assertHTMLElement(logo);

          logo.dispatchEvent(new PointerEvent('pointerdown'));
          assertEquals(
              0, toolbarProxy.handler.getCallCount('onLogoPointerDown'));
        });

    test('logo container has inline-end margin when flag enabled', async () => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      loadTimeData.overrideValues({
        contextualTasksSidePanelRearchitectureEnabled: true,
      });
      topToolbar = document.createElement('top-toolbar');
      topToolbar.title = 'Sample Thread Title';
      document.body.appendChild(topToolbar);
      await microtasksFinished();

      const logoContainer = topToolbar.shadowRoot.querySelector<HTMLElement>(
          '.top-toolbar-logo-container');
      assertHTMLElement(logoContainer);
      const computedStyle = getComputedStyle(logoContainer);
      assertEquals('12px', computedStyle.marginInlineEnd);
      assertEquals('12px', computedStyle.marginRight);
    });
  });

  suite('Pinning', () => {
    setup(async () => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      loadTimeData.overrideValues({
        enablePinButton: true,
        enablePinButtonOnSrp: false,
        isAiPage: true,
        isAimEligible: true,
        pinTooltip: 'Pin side panel',
        unpinTooltip: 'Unpin side panel',
      });
      topToolbar = document.createElement('top-toolbar');
      document.body.appendChild(topToolbar);
      await microtasksFinished();
    });

    test('hides pin button when not on AI page', async () => {
      topToolbar.isAiPage = false;
      await microtasksFinished();

      const moreButton =
          topToolbar.shadowRoot.querySelector<CrIconButtonElement>(
              '#overflowMenuButton');
      assertTrue(!!moreButton);
      moreButton.click();
      await microtasksFinished();

      const menu = topToolbar.$.overflowMenu.get();
      const pinButton =
          menu.shadowRoot.querySelector<HTMLElement>('#pinButton');
      assertFalse(!!pinButton);
    });

    test('hides pin button when pin button is not enabled', async () => {
      topToolbar.isPinButtonEnabled = false;
      await microtasksFinished();

      const moreButton =
          topToolbar.shadowRoot.querySelector<CrIconButtonElement>(
              '#overflowMenuButton');
      assertTrue(!!moreButton);
      moreButton.click();
      await microtasksFinished();

      const menu = topToolbar.$.overflowMenu.get();
      const pinButton =
          menu.shadowRoot.querySelector<HTMLElement>('#pinButton');
      assertFalse(!!pinButton);
    });

    test('handles pin button click', async () => {
      const moreButton =
          topToolbar.shadowRoot.querySelector<CrIconButtonElement>(
              '#overflowMenuButton');
      assertTrue(!!moreButton);
      moreButton.click();
      await microtasksFinished();

      const menu = topToolbar.$.overflowMenu.get();
      const pinButton =
          menu.shadowRoot.querySelector<HTMLElement>('#pinButton');
      assertTrue(!!pinButton);

      // Initially unpinned.
      assertEquals(
          pinButton.innerText.trim(), loadTimeData.getString('pinTooltip'));

      pinButton.click();
      await toolbarProxy.handler.whenCalled('pinSidePanel');
    });

    test('handles unpin button click', async () => {
      // Simulate pinned state.
      toolbarProxy.callbackRouterRemote.onSidePanelPinStateChanged(true);
      await toolbarProxy.callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();

      const moreButton =
          topToolbar.shadowRoot.querySelector<CrIconButtonElement>(
              '#overflowMenuButton');
      assertTrue(!!moreButton);
      moreButton.click();
      await microtasksFinished();

      const menu = topToolbar.$.overflowMenu.get();
      const pinButton =
          menu.shadowRoot.querySelector<HTMLElement>('#pinButton');
      assertTrue(!!pinButton);

      // Now pinned.
      assertEquals(
          pinButton.innerText.trim(), loadTimeData.getString('unpinTooltip'));

      pinButton.click();
      await toolbarProxy.handler.whenCalled('unpinSidePanel');
    });

    test('updates pin state via Mojo', async () => {
      toolbarProxy.callbackRouterRemote.onSidePanelPinStateChanged(true);
      await toolbarProxy.callbackRouterRemote.$.flushForTesting();
      await topToolbar.updateComplete;

      // Note: isPinned property on topToolbar is protected. We check via unpin
      // button in menu.
      const moreButton =
          topToolbar.shadowRoot.querySelector<CrIconButtonElement>(
              '#overflowMenuButton');
      assertTrue(!!moreButton);
      moreButton.click();
      await microtasksFinished();

      const menu = topToolbar.$.overflowMenu.get();
      const pinButton =
          menu.shadowRoot.querySelector<HTMLElement>('#pinButton');
      assertTrue(!!pinButton);
      assertEquals(
          pinButton.innerText.trim(), loadTimeData.getString('unpinTooltip'));

      // Toggling back to unpinned should update the button text.
      toolbarProxy.callbackRouterRemote.onSidePanelPinStateChanged(false);
      await toolbarProxy.callbackRouterRemote.$.flushForTesting();
      await topToolbar.updateComplete;
      await microtasksFinished();

      assertEquals(
          pinButton.innerText.trim(), loadTimeData.getString('pinTooltip'));
    });

    test('pin state listener is removed on disconnect', async () => {
      topToolbar.remove();

      toolbarProxy.callbackRouterRemote.onSidePanelPinStateChanged(true);
      await toolbarProxy.callbackRouterRemote.$.flushForTesting();
      await topToolbar.updateComplete;

      const menu = topToolbar.$.overflowMenu.get();
      assertFalse(menu.isPinned);
    });
  });

  suite('Expand button and menu for lens flows disabled', () => {
    setup(async () => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;

      loadTimeData.overrideValues({
        expandButtonEnabled: false,
        hideMenuOnAiPageEnabled: false,
        isAiPage: true,
        enablePinButton: false,
        contextualTasksEnableSpatialModelToolbarLayout: false,
      });

      topToolbar = document.createElement('top-toolbar');
      document.body.appendChild(topToolbar);
      await microtasksFinished();
    });

    const isPhone = loadTimeData.getBoolean('isSmallDeviceFormFactor');

    test('menu button visibility independent of ai page state', async () => {
      const moreButton =
          topToolbar.shadowRoot.querySelector<CrIconButtonElement>(
              '#overflowMenuButton');
      assertTrue(!!moreButton);

      // Initially visible because hideMenuOnAiPageEnabled is false, even
      // though isAiPage is initialized to true.
      assertTrue(topToolbar.isAiPage);
      assertFalse(moreButton.hidden);

      topToolbar.isAiPage = false;
      await microtasksFinished();
      assertFalse(moreButton.hidden);
    });

    test('close button does not have rounded-corner attribute', () => {
      const closeButton = topToolbar.$.closeButton;
      assertTrue(!!closeButton);
      assertFalse(closeButton.hasAttribute('rounded-corner'));
    });

    (isPhone ? test.skip : test)(
        'handles open in new tab click in menu', async () => {
          topToolbar.enableOpenInNewTabButton = true;
          await microtasksFinished();

          const overflowMenuButton =
              topToolbar.shadowRoot.querySelector<CrIconButtonElement>(
                  '#overflowMenuButton');
          assertTrue(!!overflowMenuButton);
          overflowMenuButton.click();
          await microtasksFinished();

          const menu = topToolbar.$.overflowMenu.get();
          assertTrue(menu.shadowRoot.querySelector('cr-action-menu')!.open);

          const buttons = menu.shadowRoot.querySelectorAll('button');
          const openInNewTabButton = buttons[0];
          assertTrue(!!openInNewTabButton);
          assertFalse(openInNewTabButton.disabled);
          openInNewTabButton.click();
          await toolbarProxy.handler.whenCalled('moveTaskUiToNewTab');

          topToolbar.enableOpenInNewTabButton = false;
          await microtasksFinished();
          assertTrue(openInNewTabButton.disabled);
        });

    test('handles my activity click', async () => {
      const overflowMenuButton =
          topToolbar.shadowRoot.querySelector<CrIconButtonElement>(
              '#overflowMenuButton');
      assertTrue(!!overflowMenuButton);
      overflowMenuButton.click();
      await microtasksFinished();

      const menu = topToolbar.$.overflowMenu.get();
      const buttons = menu.shadowRoot.querySelectorAll('button');
      const myActivityButton = buttons[1];
      assertTrue(!!myActivityButton);
      myActivityButton.click();
      await toolbarProxy.handler.whenCalled('openMyActivityUi');
    });

    test('handles help click', async () => {
      const overflowMenuButton =
          topToolbar.shadowRoot.querySelector<CrIconButtonElement>(
              '#overflowMenuButton');
      assertTrue(!!overflowMenuButton);
      overflowMenuButton.click();
      await microtasksFinished();

      const menu = topToolbar.$.overflowMenu.get();
      const buttons = menu.shadowRoot.querySelectorAll('button');
      const helpButton = buttons[2];
      assertTrue(!!helpButton);
      helpButton.click();
      await toolbarProxy.handler.whenCalled('openFeedbackUi');
    });

    test('calls maybeTriggerPinningPromo when AI page is shown', async () => {
      topToolbar.isAiPage = false;
      await microtasksFinished();
      toolbarProxy.handler.reset();

      topToolbar.isAiPage = true;
      await microtasksFinished();

      // <if expr="is_android">
      assertEquals(
          0, toolbarProxy.handler.getCallCount('maybeTriggerPinningPromo'));
      // </if>
      // <if expr="not is_android">
      await toolbarProxy.handler.whenCalled('maybeTriggerPinningPromo');
      // </if>
    });

    test(
        'does not call maybeTriggerPinningPromo when onboarding tooltip is showing',
        async () => {
          topToolbar.isAiPage = false;
          topToolbar.onboardingTooltipShowing = true;
          await microtasksFinished();
          toolbarProxy.handler.reset();

          topToolbar.isAiPage = true;
          await microtasksFinished();

          assertEquals(
              0, toolbarProxy.handler.getCallCount('maybeTriggerPinningPromo'));
        });
  });

  (loadTimeData.getBoolean('isSmallDeviceFormFactor') ?
       suite.skip :
       suite)('Menu for lens flows only', () => {
    setup(async () => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;

      loadTimeData.overrideValues({
        expandButtonEnabled: false,
        hideMenuOnAiPageEnabled: true,
        isAiPage: true,
        contextualTasksEnableSpatialModelToolbarLayout: false,
      });

      topToolbar = document.createElement('top-toolbar');
      document.body.appendChild(topToolbar);
      await microtasksFinished();
    });

    test('hides overflow menu button on ai page, shown for lens', async () => {
      const overflowMenuButton =
          topToolbar.shadowRoot.querySelector<CrIconButtonElement>(
              '#overflowMenuButton');
      assertTrue(!!overflowMenuButton);

      // Hidden initially because `isAiPage` is initialized to true via
      // loadTimeData.
      assertTrue(topToolbar.isAiPage);
      assertTrue(overflowMenuButton.hidden);

      topToolbar.isAiPage = false;
      await microtasksFinished();
      assertFalse(overflowMenuButton.hidden);

      topToolbar.isAiPage = true;
      await microtasksFinished();
      assertTrue(overflowMenuButton.hidden);
    });
  });

  test('shows mixed context types in favicon group', async () => {
    // topToolbar is already defined in the outer suite.
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    topToolbar = document.createElement('top-toolbar');
    document.body.appendChild(topToolbar);

    const sourcesButton =
        topToolbar.shadowRoot.querySelector<ContextualTasksFaviconGroupElement>(
            '#sources');
    assertTrue(!!sourcesButton);

    topToolbar.contextInfos = [
      {
        tab: {
          title: 'Tab 1',
          url: 'https://example.com/1',
          hasChromeTabData: false,
          tabId: 1,
        },
      },
      {
        file: {
          title: 'Sample Document',
          url: 'https://example/sample.pdf',
        },
      },
      {
        image: {
          title: 'Test Image',
          url: 'https://www.example.com/example.jpeg',
        },
      },
      {
        tab: {
          title: 'Tab 2',
          url: 'https://example.com/2',
          hasChromeTabData: false,
          tabId: 2,
        },
      },
    ];
    await microtasksFinished();

    assertFalse(sourcesButton.hidden);
    const faviconItems =
        sourcesButton.shadowRoot.querySelectorAll('.favicon-item');
    assertEquals(faviconItems.length, 4);  // 3 items + more

    const items = sourcesButton.shadowRoot.querySelectorAll<HTMLElement>(
        '.favicon-item:not(#more-items)');
    assertEquals(items.length, 3);

    // Check item 1 (tab).
    const item1 = items[0];
    assertHTMLElement(item1);
    assertTrue(item1.classList.contains('favicon-item'));
    assertFalse(
        item1.classList.contains('file-icon'));  // Ensure it's not a file icon
    assertTrue(item1.tagName !== 'CR-ICON');

    // Check item 2 (file).
    const item2 = items[1];
    assertHTMLElement(item2);  // Assert first
    assertTrue(item2.classList.contains('favicon-item'));
    assertTrue(item2.classList.contains('file-icon'));
    assertEquals(item2.tagName, 'CR-ICON');
    assertEquals(
        (item2 as CrIconElement).icon,
        loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
            'contextual_tasks:drive-pdf-filled' :
            'contextual_tasks:pdf-old');

    // Check item 3 (image).
    const item3 = items[2];
    assertHTMLElement(item3);  // Assert first
    assertTrue(item3.classList.contains('favicon-item'));
    assertEquals(item3.tagName, 'CR-ICON');
    assertEquals(
        (item3 as CrIconElement).icon,
        loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
            'contextual_tasks:image' :
            'contextual_tasks:img_icon-old');

    const moreItems =
        sourcesButton.shadowRoot.querySelector<HTMLElement>('#more-items');
    assertTrue(!!moreItems);
    assertEquals(moreItems.innerText, '+1');
  });


  test('hides new thread button when isAimEligible is false', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({isAimEligible: false});

    topToolbar = document.createElement('top-toolbar');
    document.body.appendChild(topToolbar);
    await microtasksFinished();

    const newThreadButton = topToolbar.$.newThreadButton;
    assertTrue(!!newThreadButton);
    assertTrue(newThreadButton.hidden);
  });

  test(
      'fires a single new-thread-click from the overflow menu new thread item',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          contextualTasksEnableSpatialModelToolbarLayout: true,
          contextualTasksEnableSpatialModelToolbarLayoutNewThreadInOverflow:
              true,
          isAimEligible: true,
        });

        topToolbar = document.createElement('top-toolbar');
        document.body.appendChild(topToolbar);
        await microtasksFinished();

        let newThreadClickCount = 0;
        topToolbar.addEventListener('new-thread-click', () => {
          newThreadClickCount++;
        });

        const menu = topToolbar.$.overflowMenu.get();
        await microtasksFinished();
        const newThreadButton =
            menu.shadowRoot.querySelector<HTMLElement>('#newThreadButton');
        assertTrue(!!newThreadButton);
        newThreadButton.click();
        await microtasksFinished();

        assertEquals(1, newThreadClickCount);
      });

  test('highlights overflow menu button when menu is open', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    topToolbar = document.createElement('top-toolbar');
    document.body.appendChild(topToolbar);
    await microtasksFinished();

    const overflowMenuButton =
        topToolbar.shadowRoot.querySelector<HTMLElement>('#overflowMenuButton');
    assertTrue(!!overflowMenuButton);
    assertFalse(overflowMenuButton.classList.contains('active'));

    const menu = topToolbar.$.overflowMenu.get();
    // Stubbed so the test never depends on real platform surface support.
    // The unbounded lifecycle itself is covered by unbounded_menu_test.ts.
    const dialogEl = menu.$.menu.getDialog() as UnboundedDialogElement;
    dialogEl.showUnboundedElement = () => Promise.resolve();
    dialogEl.hideUnboundedElement = () => Promise.resolve();

    // Open overflow menu
    overflowMenuButton.click();
    await microtasksFinished();

    assertTrue(overflowMenuButton.classList.contains('active'));

    // Close overflow menu
    menu.close();
    await microtasksFinished();

    assertFalse(overflowMenuButton.classList.contains('active'));
  });

  test('closes overflow menu when the side panel loses focus', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    topToolbar = document.createElement('top-toolbar');
    document.body.appendChild(topToolbar);
    await microtasksFinished();

    const overflowMenuButton =
        topToolbar.shadowRoot.querySelector<HTMLElement>('#overflowMenuButton');
    assertTrue(!!overflowMenuButton);

    overflowMenuButton.click();
    await microtasksFinished();
    assertTrue(topToolbar.$.overflowMenu.get().$.menu.open);

    // Clicking outside of the side panel (e.g. on the page contents, the Lens
    // crop frame, or a search result) blurs the side panel's window.
    window.dispatchEvent(new Event('blur'));
    await microtasksFinished();
    assertFalse(topToolbar.$.overflowMenu.get().$.menu.open);
  });

  // <if expr="not is_android">
  suite('Permission Dashboard Integration', () => {
    let toolbarUiService: TestContextualTasksToolbarUiService;

    setup(async () => {
      loadTimeData.overrideValues({
        contextualTasksSidePanelRearchitectureEnabled: true,
      });
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      toolbarUiService = toolbarProxy.toolbarUiService;
      topToolbar = document.createElement('top-toolbar');
      // Provide layout constants normally loaded by toolbar_app's
      // layout_constants.css when top-toolbar is mounted standalone in tests.
      topToolbar.style.setProperty('--location-bar-height', '34px');
      topToolbar.style.setProperty(
          '--location-bar-page-info-icon-vertical-padding', '5px');
      topToolbar.style.setProperty('--location-bar-chip-padding', '4px');
      topToolbar.style.setProperty('--location-bar-chip-icon-size', '16px');
      topToolbar.style.setProperty(
          '--location-bar-child-corner-radius', '12px');
      topToolbar.style.setProperty(
          '--location-bar-child-internal-spacing', '4px');
      document.body.appendChild(topToolbar);
      await microtasksFinished();
    });

    test(
        'hides and shows permission-dashboard, and hides and shows logo' +
            ' container based on state of request chip',
        async () => {
          const topRow = topToolbar.shadowRoot.querySelector('#top-row');
          assertTrue(!!topRow);
          const logoContainer =
              topRow.querySelector<HTMLElement>('.top-toolbar-logo-container');
          assertHTMLElement(logoContainer);
          const dashboard = topRow.querySelector<PermissionDashboardElement>(
              'permission-dashboard');
          assertHTMLElement(dashboard);

          // Initial state: `G` logo shows and permission-dashboard is hidden.
          assertTrue(dashboard.hidden);
          assertEquals('none', getComputedStyle(dashboard).display);
          assertFalse(logoContainer.hidden);
          assertEquals('flex', getComputedStyle(logoContainer).display);

          // Create request chip.
          const fakeState = {
            indicatorChip: createFakeChip(),
            requestChip: createFakeChip(
                {isVisible: true, iconName: 'webui-toolbar-shared:mic'}),
            isDividerVisible: false,
          };

          // Verify `topToolbar` DOM (dashboard visible, logo container hidden)
          // when request chip shows.
          topToolbar.permissionDashboardState = fakeState;
          await microtasksFinished();

          assertFalse(dashboard.hidden);
          assertEquals('flex', getComputedStyle(dashboard).display);
          assertTrue(!!dashboard.delegate);
          assertTrue(logoContainer.hidden);
          assertEquals('none', getComputedStyle(logoContainer).display);

          // Remove the visible chip, so that the permission dashboard is hidden
          // and the `G` logo is restored.
          topToolbar.permissionDashboardState = {
            indicatorChip: createFakeChip(),
            requestChip: createFakeChip(),
            isDividerVisible: false,
          };
          await microtasksFinished();

          assertTrue(dashboard.hidden);
          assertEquals('none', getComputedStyle(dashboard).display);
          assertFalse(logoContainer.hidden);
          assertEquals('flex', getComputedStyle(logoContainer).display);

          // Set state to dashboard to null. It should remain hidden.
          topToolbar.permissionDashboardState = null;
          await microtasksFinished();

          assertTrue(dashboard.hidden);
          assertEquals('none', getComputedStyle(dashboard).display);
          assertFalse(logoContainer.hidden);
          assertEquals('flex', getComputedStyle(logoContainer).display);
        });

    test(
        'hides and shows permission-dashboard, and hides and shows logo' +
            ' container based on state of indicator chip',
        async () => {
          const topRow = topToolbar.shadowRoot.querySelector('#top-row');
          assertTrue(!!topRow);
          const logoContainer =
              topRow.querySelector<HTMLElement>('.top-toolbar-logo-container');
          assertHTMLElement(logoContainer);
          const dashboard = topRow.querySelector<PermissionDashboardElement>(
              'permission-dashboard');
          assertHTMLElement(dashboard);

          // Initial state: `G` logo shows and permission-dashboard is hidden.
          assertTrue(dashboard.hidden);
          assertEquals('none', getComputedStyle(dashboard).display);
          assertFalse(logoContainer.hidden);
          assertEquals('flex', getComputedStyle(logoContainer).display);

          // Create indicator chip.
          const fakeState = {
            indicatorChip: createFakeChip(
                {isVisible: true, iconName: 'webui-toolbar-shared:videocam'}),
            requestChip: createFakeChip(),
            isDividerVisible: false,
          };

          // Verify `topToolbar` DOM (dashboard visible, logo container hidden)
          // when indicator chip shows.
          topToolbar.permissionDashboardState = fakeState;
          await microtasksFinished();

          assertFalse(dashboard.hidden);
          assertEquals('flex', getComputedStyle(dashboard).display);
          assertTrue(!!dashboard.delegate);
          assertTrue(logoContainer.hidden);
          assertEquals('none', getComputedStyle(logoContainer).display);

          // Remove the visible chip, so that the permission dashboard is hidden
          // and the `G` logo is restored.
          topToolbar.permissionDashboardState = {
            indicatorChip: createFakeChip(),
            requestChip: createFakeChip(),
            isDividerVisible: false,
          };
          await microtasksFinished();

          assertTrue(dashboard.hidden);
          assertEquals('none', getComputedStyle(dashboard).display);
          assertFalse(logoContainer.hidden);
          assertEquals('flex', getComputedStyle(logoContainer).display);
        });

    test(
        'loads initial state and updates on onPermissionDashboardStateChanged',
        async () => {
          await toolbarUiService.whenCalled('getInitialState');

          const topRow = topToolbar.shadowRoot.querySelector('#top-row');
          assertTrue(!!topRow);
          const dashboard =
              topRow.querySelector<HTMLElement>('permission-dashboard');
          assertHTMLElement(dashboard);
          assertTrue(dashboard.hidden);

          // Push an update over the observer callback router.
          const observerRemote = toolbarProxy.bindToolbarUiObserverRemote();
          const pushedState = {
            indicatorChip: createFakeChip(),
            requestChip: createFakeChip(
                {isVisible: true, iconName: 'webui-toolbar-shared:mic'}),
            isDividerVisible: false,
          };
          observerRemote.onPermissionDashboardStateChanged(pushedState);
          await observerRemote.$.flushForTesting();
          await microtasksFinished();

          assertDeepEquals(pushedState, topToolbar.permissionDashboardState);
          assertFalse(dashboard.hidden);
        });

    test('forwards permission chip delegate calls to service', async () => {
      topToolbar.permissionDashboardState = {
        indicatorChip: createFakeChip(),
        requestChip: createFakeChip({
          isVisible: true,
          isFullyCollapsed: true,
          iconName: 'webui-toolbar-shared:mic',
        }),
        isDividerVisible: false,
      };
      await microtasksFinished();

      const topRow = topToolbar.shadowRoot.querySelector('#top-row');
      assertTrue(!!topRow);
      const dashboard = topRow.querySelector<PermissionDashboardElement>(
          'permission-dashboard');
      assertTrue(!!dashboard);
      assertTrue(!!dashboard.delegate);

      dashboard.delegate.onChipClicked(
          LhsChipIdentifier.kPermissionRequest, true, 7);
      assertDeepEquals(
          [LhsChipIdentifier.kPermissionRequest, true, 7],
          await toolbarUiService.whenCalled('onChipClicked'));

      dashboard.delegate.onChipPointerEntered(
          LhsChipIdentifier.kPermissionRequest);
      assertEquals(
          LhsChipIdentifier.kPermissionRequest,
          await toolbarUiService.whenCalled('onChipPointerEntered'));

      dashboard.delegate.onChipPointerExited(
          LhsChipIdentifier.kPermissionRequest);
      assertEquals(
          LhsChipIdentifier.kPermissionRequest,
          await toolbarUiService.whenCalled('onChipPointerExited'));

      dashboard.delegate.onChipMousePressed(
          LhsChipIdentifier.kPermissionRequest);
      assertEquals(
          LhsChipIdentifier.kPermissionRequest,
          await toolbarUiService.whenCalled('onChipMousePressed'));

      dashboard.delegate.onChipExpandAnimationEnded(
          LhsChipIdentifier.kPermissionIndicator);
      assertEquals(
          LhsChipIdentifier.kPermissionIndicator,
          await toolbarUiService.whenCalled('onChipExpandAnimationEnded'));

      dashboard.delegate.onChipCollapseAnimationEnded(
          LhsChipIdentifier.kPermissionIndicator);
      assertEquals(
          LhsChipIdentifier.kPermissionIndicator,
          await toolbarUiService.whenCalled('onChipCollapseAnimationEnded'));
    });

    test(
        'registers super G button help bubble anchor only when logo is shown',
        () => {
          const anchorStatuses = topToolbar.getSortedAnchorStatusesForTesting();
          const gButtonStatus = anchorStatuses.find(
              ([id]: [string, boolean]) =>
                  id === 'kContextualTasksSuperGButtonElementId');
          assertTrue(!!gButtonStatus);
          assertTrue(gButtonStatus[1]);
        });

    test(
        'matches logo-to-title spacing when permission chip replaces logo',
        async () => {
          topToolbar.style.width = '360px';
          topToolbar.title = 'Sample thread title';
          topToolbar.isAimEligible = true;
          await microtasksFinished();

          const topRow =
              topToolbar.shadowRoot.querySelector<HTMLElement>('#top-row')!;
          const logoContainer =
              topRow.querySelector<HTMLElement>('.top-toolbar-logo-container')!;
          const titleEl =
              topRow.querySelector<HTMLElement>('.top-toolbar-title')!;
          const dashboard =
              topRow.querySelector<HTMLElement>('permission-dashboard')!;

          const logoToTitleGap = titleEl.getBoundingClientRect().left -
              logoContainer.getBoundingClientRect().right;
          assertEquals(12, Math.round(logoToTitleGap));

          topToolbar.permissionDashboardState = {
            indicatorChip: createFakeChip(),
            requestChip: createFakeChip({
              isVisible: true,
              isFullyCollapsed: true,
              iconName: 'webui-toolbar-shared:mic',
            }),
            isDividerVisible: false,
          };
          await microtasksFinished();

          assertTrue(!!dashboard.shadowRoot);
          const requestChip =
              dashboard.shadowRoot.querySelector<HTMLElement>('#request-chip');
          assertTrue(!!requestChip);
          assertEquals(
              24, Math.round(requestChip.getBoundingClientRect().width));
          assertEquals(
              24, Math.round(requestChip.getBoundingClientRect().height));
          const chipToTitleGap = titleEl.getBoundingClientRect().left -
              requestChip.getBoundingClientRect().right;
          assertEquals(12, Math.round(chipToTitleGap));
        });

    test(
        'applies contrasting chip pill styles and keeps action buttons in' +
            ' bounds when expanded chip overflows narrow toolbar',
        async () => {
          topToolbar.style.width = '220px';
          topToolbar.title = 'Sample thread title';
          topToolbar.isAimEligible = true;
          topToolbar.isAiPage = false;
          await microtasksFinished();

          const topRow =
              topToolbar.shadowRoot.querySelector<HTMLElement>('#top-row')!;
          const dashboard =
              topRow.querySelector<HTMLElement>('permission-dashboard')!;

          // Show both a blocked activity indicator chip and a request chip with
          // divider cutout.
          topToolbar.permissionDashboardState = {
            indicatorChip: createFakeChip({
              isVisible: true,
              isFullyCollapsed: true,
              iconName: 'webui-toolbar-shared:videocam_off',
              theme: PermissionChipTheme.kBlockedActivityIndicator,
            }),
            requestChip: createFakeChip({
              isVisible: true,
              isFullyCollapsed: true,
              iconName: 'webui-toolbar-shared:mic',
              theme: PermissionChipTheme.kNormalVisibility,
            }),
            isDividerVisible: true,
          };
          await microtasksFinished();

          assertEquals(
              '',
              getComputedStyle(dashboard)
                  .getPropertyValue('--chip-box-shadow')
                  .trim());
          assertTrue(!!dashboard.shadowRoot);
          const indicatorChip = dashboard.shadowRoot.querySelector<HTMLElement>(
              '#indicator-chip')!;
          const requestChip =
              dashboard.shadowRoot.querySelector<HTMLElement>('#request-chip')!;
          assertTrue(requestChip.hasAttribute('has-divider'));

          const innerIndicatorButton =
              indicatorChip.shadowRoot!.querySelector<HTMLElement>('#chip')!;
          const innerRequestButton =
              requestChip.shadowRoot!.querySelector<HTMLElement>('#chip')!;
          const testChipBgColor = 'rgb(18, 52, 86)';
          document.body.style.setProperty(
              '--color-sys-omnibox-container', testChipBgColor);
          try {
            if (window.matchMedia('(prefers-color-scheme: light)').matches) {
              assertEquals(
                  testChipBgColor,
                  getComputedStyle(innerIndicatorButton).backgroundColor);
              assertEquals(
                  testChipBgColor,
                  getComputedStyle(innerRequestButton).backgroundColor);
            } else {
              assertEquals(
                  '',
                  getComputedStyle(dashboard)
                      .getPropertyValue('--color-omnibox-chip-background')
                      .trim());
            }
          } finally {
            document.body.style.removeProperty('--color-sys-omnibox-container');
          }

          // Expand request chip with a long label that exceeds the 220px
          // toolbar width and verify the chip pill shrinks and ellipsizes
          // cleanly while keeping overflow and close buttons in bounds.
          toolbarUiService.resetResolver('onChipExpandAnimationEnded');
          topToolbar.permissionDashboardState = {
            indicatorChip: createFakeChip({
              isVisible: true,
              isFullyCollapsed: true,
              iconName: 'webui-toolbar-shared:videocam_off',
              theme: PermissionChipTheme.kBlockedActivityIndicator,
            }),
            requestChip: createFakeChip({
              isVisible: true,
              isFullyCollapsed: false,
              iconName: 'webui-toolbar-shared:mic',
              theme: PermissionChipTheme.kNormalVisibility,
              message:
                  'Very long permission request label that exceeds toolbar width',
            }),
            isDividerVisible: true,
          };
          await toolbarUiService.whenCalled('onChipExpandAnimationEnded');
          await microtasksFinished();

          const messageEl =
              requestChip.shadowRoot!.querySelector<HTMLElement>('#message')!;
          innerRequestButton.style.transition = 'none';
          messageEl.style.transition = 'none';
          const actionButtons =
              topRow.querySelector<HTMLElement>('.top-toolbar-action-buttons')!;
          const overflowButton =
              topToolbar.shadowRoot.querySelector<HTMLElement>(
                  '#overflowMenuButton')!;
          assertFalse(overflowButton.hidden);
          const topRowRight = topRow.getBoundingClientRect().right;
          const dashboardRight = dashboard.getBoundingClientRect().right;
          const innerButtonRight =
              innerRequestButton.getBoundingClientRect().right;
          const messageRight = messageEl.getBoundingClientRect().right;
          const actionButtonsLeft = actionButtons.getBoundingClientRect().left;
          const overflowLeft = overflowButton.getBoundingClientRect().left;
          const overflowRight = overflowButton.getBoundingClientRect().right;
          const closeLeft =
              topToolbar.$.closeButton.getBoundingClientRect().left;
          const closeRight =
              topToolbar.$.closeButton.getBoundingClientRect().right;
          assertEquals(
              24, Math.round(indicatorChip.getBoundingClientRect().width));
          assertTrue(innerButtonRight <= dashboardRight + 1);
          assertTrue(messageRight < innerButtonRight);
          assertTrue(messageEl.clientWidth > 0);
          assertTrue(messageEl.scrollWidth > messageEl.clientWidth);
          assertEquals(12, Math.round(actionButtonsLeft - dashboardRight));
          assertTrue(overflowButton.getBoundingClientRect().width > 0);
          assertTrue(
              topToolbar.$.closeButton.getBoundingClientRect().width > 0);
          assertTrue(dashboardRight <= actionButtonsLeft + 1);
          assertTrue(dashboardRight <= overflowLeft + 1);
          assertTrue(overflowRight <= closeLeft + 1);
          assertTrue(closeRight <= topRowRight + 1);
        });
  });
  // </if>

  suite('Profile indicator', () => {
    setup(async () => {
      loadTimeData.overrideValues({
        contextualTasksSidePanelRearchitectureEnabled: true,
      });
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      topToolbar = document.createElement('top-toolbar');
      document.body.appendChild(topToolbar);
      await microtasksFinished();
    });

    test('hides profile indicator when avatar url is empty', () => {
      assertEquals('', topToolbar.profileAvatarUrl);
      const profileIndicator =
          topToolbar.shadowRoot.querySelector('#profileIndicator');
      assertEquals(null, profileIndicator);
    });

    test(
        'hides profile indicator when rearchitecture is disabled', async () => {
          loadTimeData.overrideValues({
            contextualTasksSidePanelRearchitectureEnabled: false,
          });
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          topToolbar = document.createElement('top-toolbar');
          topToolbar.profileAvatarUrl = 'data:image/png;base64,fakeImageData';
          document.body.appendChild(topToolbar);
          await microtasksFinished();

          const profileIndicator =
              topToolbar.shadowRoot.querySelector('#profileIndicator');
          assertEquals(null, profileIndicator);
        });

    test(
        'shows profile indicator with avatar image when avatar url is set',
        async () => {
          topToolbar.profileAvatarUrl = 'data:image/png;base64,fakeImageData';
          await microtasksFinished();

          const profileIndicator =
              topToolbar.shadowRoot.querySelector<HTMLElement>(
                  '#profileIndicator');
          assertTrue(!!profileIndicator);

          const avatarImg = profileIndicator.querySelector<HTMLImageElement>(
              '.profile-avatar-img');
          assertTrue(!!avatarImg);
          assertEquals('data:image/png;base64,fakeImageData', avatarImg.src);
        });

    test(
        'renders profile indicator with chrome placeholder avatar',
        async () => {
          topToolbar.profileAvatarUrl =
              'chrome://theme/IDR_PROFILE_AVATAR_PLACEHOLDER_LARGE';
          await microtasksFinished();

          const profileIndicator =
              topToolbar.shadowRoot.querySelector<HTMLElement>(
                  '#profileIndicator');
          assertTrue(!!profileIndicator);

          const avatarImg = profileIndicator.querySelector<HTMLImageElement>(
              '.profile-avatar-img');
          assertTrue(!!avatarImg);
          assertEquals(
              'chrome://theme/IDR_PROFILE_AVATAR_PLACEHOLDER_LARGE',
              avatarImg.src);
        });

    test('updates avatar url via mojo setProfileAvatarUrl', async () => {
      topToolbar.profileAvatarUrl =
          'chrome://theme/IDR_PROFILE_AVATAR_PLACEHOLDER_LARGE';
      await microtasksFinished();

      toolbarProxy.callbackRouterRemote.setProfileAvatarUrl(
          'data:image/png;base64,pushedAvatar');
      await microtasksFinished();

      const profileIndicator =
          topToolbar.shadowRoot.querySelector<HTMLElement>('#profileIndicator');
      assertTrue(!!profileIndicator);
      const avatarImg = profileIndicator.querySelector<HTMLImageElement>(
          '.profile-avatar-img');
      assertTrue(!!avatarImg);
      assertEquals('data:image/png;base64,pushedAvatar', avatarImg.src);

      toolbarProxy.callbackRouterRemote.setProfileAvatarUrl('');
      await microtasksFinished();
      assertEquals(
          null, topToolbar.shadowRoot.querySelector('#profileIndicator'));
    });

    test('opens account menu when profile indicator is clicked', async () => {
      topToolbar.profileAvatarUrl = 'data:image/png;base64,fakeImageData';
      await microtasksFinished();
      assertEquals(null, topToolbar.$.accountMenu.getIfExists());

      const profileIndicator =
          topToolbar.shadowRoot.querySelector<HTMLElement>('#profileIndicator');
      assertTrue(!!profileIndicator);
      assertEquals('menu', profileIndicator.getAttribute('aria-haspopup'));
      profileIndicator.click();
      await microtasksFinished();

      const accountMenu = topToolbar.$.accountMenu.getIfExists();
      assertTrue(!!accountMenu);
      assertTrue(accountMenu.$.menu.open);
    });

    test('closes account menu when the window loses focus', async () => {
      topToolbar.profileAvatarUrl = 'data:image/png;base64,fakeImageData';
      await microtasksFinished();

      const profileIndicator =
          topToolbar.shadowRoot.querySelector<HTMLElement>('#profileIndicator');
      assertTrue(!!profileIndicator);
      profileIndicator.click();
      await microtasksFinished();
      const accountMenu = topToolbar.$.accountMenu.get();
      assertTrue(accountMenu.$.menu.open);

      window.dispatchEvent(new Event('blur'));
      await microtasksFinished();
      assertFalse(accountMenu.$.menu.open);
    });

    test('shows account name and email in account menu', async () => {
      loadTimeData.overrideValues({accountMenuNameAndEmail: '$1 - $2'});
      topToolbar.profileAvatarUrl = 'data:image/png;base64,fakeImageData';
      toolbarProxy.callbackRouterRemote.setAccountInfo(
          'Jane Doe', 'janedoe@gmail.com');
      await microtasksFinished();

      const profileIndicator =
          topToolbar.shadowRoot.querySelector<HTMLElement>('#profileIndicator');
      assertTrue(!!profileIndicator);
      profileIndicator.click();
      await microtasksFinished();

      const accountMenu = topToolbar.$.accountMenu.get();
      const accountInfo =
          accountMenu.shadowRoot.querySelector<HTMLElement>('#accountInfo');
      assertTrue(!!accountInfo);
      assertEquals('Jane Doe - janedoe@gmail.com', accountInfo.textContent);

      toolbarProxy.callbackRouterRemote.setAccountInfo('', 'other@gmail.com');
      await microtasksFinished();
      assertEquals('other@gmail.com', accountInfo.textContent);
    });

    test('opens manage account page from account menu', async () => {
      topToolbar.profileAvatarUrl = 'data:image/png;base64,fakeImageData';
      await microtasksFinished();

      const profileIndicator =
          topToolbar.shadowRoot.querySelector<HTMLElement>('#profileIndicator');
      assertTrue(!!profileIndicator);
      profileIndicator.click();
      await microtasksFinished();

      const accountMenu = topToolbar.$.accountMenu.get();
      const manageAccountButton =
          accountMenu.shadowRoot.querySelector<HTMLElement>(
              '#manageAccountButton');
      assertTrue(!!manageAccountButton);
      manageAccountButton.click();
      await toolbarProxy.handler.whenCalled('openManageAccountUi');
      assertFalse(accountMenu.$.menu.open);
    });

    test('signs out from account menu', async () => {
      topToolbar.profileAvatarUrl = 'data:image/png;base64,fakeImageData';
      await microtasksFinished();

      const profileIndicator =
          topToolbar.shadowRoot.querySelector<HTMLElement>('#profileIndicator');
      assertTrue(!!profileIndicator);
      profileIndicator.click();
      await microtasksFinished();

      const accountMenu = topToolbar.$.accountMenu.get();
      const signOutButton =
          accountMenu.shadowRoot.querySelector<HTMLElement>('#signOutButton');
      assertTrue(!!signOutButton);
      signOutButton.click();
      await toolbarProxy.handler.whenCalled('openLogOutFlow');
      assertFalse(accountMenu.$.menu.open);
    });

    test('opens profile tooltip on hover', async () => {
      topToolbar.profileAvatarUrl = 'data:image/png;base64,fakeImageData';
      topToolbar.accountFullName = 'Jane Doe';
      topToolbar.accountEmail = 'janedoe@gmail.com';
      await microtasksFinished();

      const profileIndicator =
          topToolbar.shadowRoot.querySelector<HTMLElement>('#profileIndicator');
      assertTrue(!!profileIndicator);

      const tooltip =
          topToolbar.shadowRoot.querySelector<ProfileTooltipElement>(
              '#profileTooltip');
      assertTrue(!!tooltip);
      assertEquals('Jane Doe', tooltip.fullName);
      assertEquals('janedoe@gmail.com', tooltip.email);
      assertFalse(tooltip.isOpen);

      const mockTimer = new MockTimer();
      mockTimer.install();
      profileIndicator.dispatchEvent(new PointerEvent('pointerenter'));
      mockTimer.tick(500);
      assertTrue(tooltip.isOpen);

      profileIndicator.dispatchEvent(new PointerEvent('pointerleave'));
      mockTimer.tick(100);
      mockTimer.uninstall();
      await microtasksFinished();
      assertFalse(tooltip.isOpen);
    });

    test('closes profile tooltip when the side panel loses focus', async () => {
      topToolbar.profileAvatarUrl = 'data:image/png;base64,fakeImageData';
      topToolbar.accountFullName = 'Jane Doe';
      topToolbar.accountEmail = 'janedoe@gmail.com';
      await microtasksFinished();

      const profileIndicator =
          topToolbar.shadowRoot.querySelector<HTMLElement>('#profileIndicator');
      assertTrue(!!profileIndicator);
      const tooltip =
          topToolbar.shadowRoot.querySelector<ProfileTooltipElement>(
              '#profileTooltip');
      assertTrue(!!tooltip);

      const mockTimer = new MockTimer();
      mockTimer.install();
      profileIndicator.dispatchEvent(new PointerEvent('pointerenter'));
      mockTimer.tick(500);
      mockTimer.uninstall();
      await microtasksFinished();
      assertTrue(tooltip.isOpen);

      window.dispatchEvent(new Event('blur'));
      await microtasksFinished();
      assertFalse(tooltip.isOpen);
    });

    test('clicking the profile indicator hides the tooltip', async () => {
      topToolbar.profileAvatarUrl = 'data:image/png;base64,fakeImageData';
      await microtasksFinished();

      const profileIndicator =
          topToolbar.shadowRoot.querySelector<HTMLElement>('#profileIndicator');
      assertTrue(!!profileIndicator);
      const tooltip =
          topToolbar.shadowRoot.querySelector<ProfileTooltipElement>(
              '#profileTooltip');
      assertTrue(!!tooltip);
      await tooltip.show(profileIndicator);
      assertTrue(tooltip.isOpen);

      profileIndicator.click();
      await microtasksFinished();
      assertFalse(tooltip.isOpen);
    });

    test('labels sign out based on signed in account count', async () => {
      loadTimeData.overrideValues({
        accountMenuSignOut: 'Sign out',
        accountMenuSignOutOfAllAccounts: 'Sign out of all accounts',
      });
      topToolbar.profileAvatarUrl = 'data:image/png;base64,fakeImageData';
      toolbarProxy.callbackRouterRemote.setSignedInAccountCount(1);
      await microtasksFinished();

      const profileIndicator =
          topToolbar.shadowRoot.querySelector<HTMLElement>('#profileIndicator');
      assertTrue(!!profileIndicator);
      profileIndicator.click();
      await microtasksFinished();

      const accountMenu = topToolbar.$.accountMenu.get();
      const signOutButton =
          accountMenu.shadowRoot.querySelector<HTMLElement>('#signOutButton');
      assertTrue(!!signOutButton);
      assertEquals('Sign out', signOutButton.textContent.trim());

      toolbarProxy.callbackRouterRemote.setSignedInAccountCount(2);
      await microtasksFinished();
      assertEquals(
          'Sign out of all accounts', signOutButton.textContent.trim());
    });

    test('records account menu metrics', async () => {
      const metrics = fakeMetricsPrivate();
      assertEquals(
          0,
          metrics.count('ContextualTasks.WebUI.AccountMenuButton.Shown', true));

      topToolbar.profileAvatarUrl = 'data:image/png;base64,fakeImageData';
      await microtasksFinished();
      assertEquals(
          1,
          metrics.count('ContextualTasks.WebUI.AccountMenuButton.Shown', true));
      assertEquals(
          0, metrics.count('ContextualTasks.WebUI.AccountMenuButton.Shown', 0));

      // Updating the avatar URL while already visible should not re-record.
      topToolbar.profileAvatarUrl = 'data:image/png;base64,updatedImageData';
      await microtasksFinished();
      assertEquals(
          1,
          metrics.count('ContextualTasks.WebUI.AccountMenuButton.Shown', true));

      const profileIndicator =
          topToolbar.shadowRoot.querySelector<HTMLElement>('#profileIndicator');
      assertTrue(!!profileIndicator);
      profileIndicator.dispatchEvent(new PointerEvent('pointerenter'));
      assertEquals(
          1,
          metrics.count(
              'ContextualTasks.WebUI.UserAction.HoverAccountMenuButton', true));

      profileIndicator.click();
      await microtasksFinished();
      assertEquals(
          1,
          metrics.count(
              'ContextualTasks.WebUI.UserAction.OpenAccountMenu', true));

      const accountMenu = topToolbar.$.accountMenu.get();
      accountMenu.shadowRoot.querySelector<HTMLElement>(
                                '#manageAccountButton')!.click();
      assertEquals(
          1,
          metrics.count(
              'ContextualTasks.WebUI.UserAction.ManageAccountFromAccountMenu',
              true));

      profileIndicator.click();
      await microtasksFinished();
      accountMenu.shadowRoot.querySelector<HTMLElement>(
                                '#signOutButton')!.click();
      assertEquals(
          1,
          metrics.count(
              'ContextualTasks.WebUI.UserAction.SignOutFromAccountMenu', true));

      // Hiding and showing the button again records another impression.
      topToolbar.profileAvatarUrl = '';
      await microtasksFinished();
      topToolbar.profileAvatarUrl = 'data:image/png;base64,fakeImageData';
      await microtasksFinished();
      assertEquals(
          2,
          metrics.count('ContextualTasks.WebUI.AccountMenuButton.Shown', true));
    });
  });

  suite('Dogfood feedback', () => {
    async function createTopToolbar(dogfoodFeedbackEnabled: boolean) {
      loadTimeData.overrideValues({
        contextualTasksDogfoodFeedbackEnabled: dogfoodFeedbackEnabled,
      });
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      topToolbar = document.createElement('top-toolbar');
      document.body.appendChild(topToolbar);
      await microtasksFinished();
    }

    test('hides dogfood feedback button when disabled', async () => {
      await createTopToolbar(/*dogfoodFeedbackEnabled=*/ false);

      assertEquals(
          null, topToolbar.shadowRoot.querySelector('#dogfoodFeedbackButton'));
    });

    test('shows dogfood feedback button when enabled', async () => {
      await createTopToolbar(/*dogfoodFeedbackEnabled=*/ true);

      const button = topToolbar.shadowRoot.querySelector<CrIconButtonElement>(
          '#dogfoodFeedbackButton');
      assertTrue(!!button);
      assertEquals('Submit Contextual Tasks Dogfood Feedback', button.title);
      assertEquals(
          'Submit Contextual Tasks Dogfood Feedback',
          button.getAttribute('aria-label'));
      // Placed first in the action buttons, so the other buttons keep their
      // positions.
      const actionButtons =
          topToolbar.shadowRoot.querySelector('.top-toolbar-action-buttons');
      assertTrue(!!actionButtons);
      assertEquals(button, actionButtons.firstElementChild);
    });

    test('dogfood feedback button opens feedback form', async () => {
      await createTopToolbar(/*dogfoodFeedbackEnabled=*/ true);

      const button = topToolbar.shadowRoot.querySelector<CrIconButtonElement>(
          '#dogfoodFeedbackButton');
      assertTrue(!!button);
      button.click();
      await toolbarProxy.handler.whenCalled('openDogfoodFeedback');
      assertEquals(1, toolbarProxy.handler.getCallCount('openDogfoodFeedback'));
    });
  });
});
