// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://customize-chrome-side-panel.top-chrome/app.js';

import type {AppElement} from 'chrome://customize-chrome-side-panel.top-chrome/app.js';
import type {BackgroundCollection, CustomizeChromePageRemote, ManagementNoticeState} from 'chrome://customize-chrome-side-panel.top-chrome/customize_chrome.mojom-webui.js';
import {browserProxyFactory as customizeChromeBrowserProxyFactory, CustomizeChromePageHandlerRemote, CustomizeChromeSection, NewTabPageType} from 'chrome://customize-chrome-side-panel.top-chrome/customize_chrome.mojom-webui.js';
import type {AgentSettings} from 'chrome://customize-chrome-side-panel.top-chrome/customize_toolbar.mojom-webui.js';
import {AgentEntryPointPosition, AgentFlyoutContent, AgentHoverBehavior, AgentLeftClickAction, AgentSidePanelPosition, AgentTabIndicatorStyle, browserProxyFactory as customizeToolbarBrowserProxyFactory, CustomizeToolbarHandlerRemote} from 'chrome://customize-chrome-side-panel.top-chrome/customize_toolbar.mojom-webui.js';
import {browserProxyFactory as widgetPlatformBrowserProxyFactory, PageHandlerRemote as WidgetPlatformPageHandlerRemote} from 'chrome://customize-chrome-side-panel.top-chrome/widget_platform.mojom-webui.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {getDeepActiveElement} from 'chrome://resources/js/util.js';
import {assertEquals, assertFalse, assertGE, assertGT, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from './test_support.js';

// Installs a toolbar handler mock without actions, so that the toolbar page
// doesn't depend on the browser.
function installToolbarHandlerMock() {
  const toolbarHandler = installMock(
      CustomizeToolbarHandlerRemote, (mock: CustomizeToolbarHandlerRemote) => {
        const {instance} =
            customizeToolbarBrowserProxyFactory.createForTest(mock);
        customizeToolbarBrowserProxyFactory.setInstance(instance);
      });
  toolbarHandler.setResultFor('listActions', Promise.resolve({actions: []}));
  toolbarHandler.setResultFor(
      'listCategories', Promise.resolve({categories: []}));
  const agentSettings: AgentSettings = {
    entryPointPosition: AgentEntryPointPosition.kRightOfOmnibox,
    followGlicPositionSupported: false,
    leftClickAction: AgentLeftClickAction.kOpenFlyout,
    sidePanelPosition: AgentSidePanelPosition.kRight,
    hoverBehavior: AgentHoverBehavior.kOff,
    hoverDelay: {microseconds: 300000n},
    tabIndicatorStyle: AgentTabIndicatorStyle.kRightOfTab,
    aroundTabIndicatorSupported: false,
    flyoutContent: AgentFlyoutContent.kChrome,
    showNotificationCenterButton: false,
    showActuationOverlay: true,
  };
  toolbarHandler.setResultFor(
      'getAgentSettings', Promise.resolve({settings: agentSettings}));
  toolbarHandler.setResultFor(
      'getIsCustomized', Promise.resolve({customized: false}));
  toolbarHandler.setResultFor(
      'getIsAgentsCustomized', Promise.resolve({customized: false}));
}

suite('AppTest', () => {
  let customizeChromeApp: AppElement;
  let handler: TestMock<CustomizeChromePageHandlerRemote>;
  let callbackRouter: CustomizeChromePageRemote;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = installMock(
        CustomizeChromePageHandlerRemote,
        (mock: CustomizeChromePageHandlerRemote) => {
          const {instance, remote} =
              customizeChromeBrowserProxyFactory.createForTest(mock);
          customizeChromeBrowserProxyFactory.setInstance(instance);
          callbackRouter = remote;
        });
    handler.setResultFor('getBackgroundImages', new Promise(() => {}));
    handler.setResultFor('getBackgroundCollections', new Promise(() => {}));
    customizeChromeApp = document.createElement('customize-chrome-app');
    document.body.appendChild(customizeChromeApp);
    return microtasksFinished();
  });

  test('app changes pages', async () => {
    const testCollection: BackgroundCollection = {
      id: 'test',
      label: 'test',
      previewImageUrl: 'https://test.jpg',
      imageVerified: false,
    };

    // Test initial page state.
    assertTrue(
        customizeChromeApp.$.overviewPage.classList.contains('selected'));
    assertEquals(document.body, document.activeElement);

    // Send event for edit theme being clicked.
    customizeChromeApp.$.appearanceElement.dispatchEvent(
        new Event('edit-theme-click'));
    await microtasksFinished();
    // Current page should now be categories.
    const categoriesPage =
        customizeChromeApp.shadowRoot.querySelector('#categoriesPage');
    assertTrue(!!categoriesPage);
    assertTrue(categoriesPage.classList.contains('selected'));
    assertEquals(customizeChromeApp, document.activeElement);
    assertEquals(
        categoriesPage.shadowRoot!.querySelector('#heading')!.shadowRoot!
            .querySelector('#backButton'),
        getDeepActiveElement());

    // Send event for category selected.
    categoriesPage.dispatchEvent(new CustomEvent<BackgroundCollection>(
        'collection-select', {detail: testCollection}));
    await microtasksFinished();
    // Current page should now be themes.
    const themesPage =
        customizeChromeApp.shadowRoot.querySelector('#themesPage');
    assertTrue(!!themesPage);
    assertTrue(themesPage.classList.contains('selected'));
    assertEquals(customizeChromeApp, document.activeElement);
    assertEquals(
        themesPage.shadowRoot!.querySelector('#heading')!.shadowRoot!
            .querySelector('#backButton'),
        getDeepActiveElement());

    // Send event for back click.
    themesPage.dispatchEvent(new Event('back-click'));
    await microtasksFinished();
    // Current page should now be categories.
    assertTrue(categoriesPage.classList.contains('selected'));
    assertEquals(customizeChromeApp, document.activeElement);

    // Send event for upload image.
    categoriesPage.dispatchEvent(new Event('local-image-upload'));
    await microtasksFinished();
    // Current page should now be overview.
    assertTrue(
        customizeChromeApp.$.overviewPage.classList.contains('selected'));
    assertEquals(customizeChromeApp, document.activeElement);

    // Set page back to categories.
    customizeChromeApp.$.appearanceElement.dispatchEvent(
        new Event('edit-theme-click'));
    await microtasksFinished();
    assertEquals(customizeChromeApp, document.activeElement);

    // Send event for back click.
    categoriesPage.dispatchEvent(new Event('back-click'));
    await microtasksFinished();
    // Current page should now be overview.
    assertTrue(
        customizeChromeApp.$.overviewPage.classList.contains('selected'));
    assertEquals(customizeChromeApp, document.activeElement);
  });

  test('app requests scroll to section update', () => {
    window.dispatchEvent(new Event('load'));
    assertGE(handler.getCallCount('updateScrollToSection'), 1);
  });

  test('app scrolls to section', async () => {
    const sections = customizeChromeApp.shadowRoot.querySelectorAll('.section');
    const sectionsScrolledTo: Element[] = [];
    sections.forEach((section) => {
      section.scrollIntoView = () => sectionsScrolledTo.push(section);
    });

    customizeChromeApp.$.appearanceElement.dispatchEvent(
        new Event('edit-theme-click'));
    callbackRouter.scrollToSection(CustomizeChromeSection.kShortcuts);
    await callbackRouter.$.flushForTesting();

    assertEquals(1, sectionsScrolledTo.length);
    assertEquals(
        customizeChromeApp.shadowRoot.querySelector('#shortcuts'),
        sectionsScrolledTo[0]);
    assertTrue(
        customizeChromeApp.$.overviewPage.classList.contains('selected'));
  });

  test('app has no side panel header', () => {
    assertFalse(!!customizeChromeApp.shadowRoot.querySelector('#header'));
    const container =
        customizeChromeApp.shadowRoot.querySelector<HTMLElement>('#container')!;
    assertEquals('8px', getComputedStyle(container).paddingTop);
  });

  suite('SidePanelHeader', () => {
    let originalEnabled: boolean;

    suiteSetup(() => {
      originalEnabled = loadTimeData.getBoolean('sidePanelHeaderEnabled');
      loadTimeData.overrideValues({sidePanelHeaderEnabled: true});
      installToolbarHandlerMock();
    });

    suiteTeardown(() => {
      loadTimeData.overrideValues({sidePanelHeaderEnabled: originalEnabled});
    });

    function getHeaderHeading(): HTMLElement {
      const heading = customizeChromeApp.shadowRoot.querySelector<HTMLElement>(
          '#header h1');
      assertTrue(!!heading);
      return heading;
    }

    function getHeaderTitle(): string {
      return getHeaderHeading().textContent.trim();
    }

    function getHeaderBackButton(): HTMLElement|null {
      return customizeChromeApp.shadowRoot.querySelector<HTMLElement>(
          '#header #backButton');
    }

    function getHeaderIcon(): HTMLElement|null {
      return customizeChromeApp.shadowRoot.querySelector<HTMLElement>(
          '#header #headerIcon');
    }

    async function openCategories(): Promise<Element> {
      customizeChromeApp.$.appearanceElement.dispatchEvent(
          new Event('edit-theme-click'));
      await microtasksFinished();
      return customizeChromeApp.shadowRoot.querySelector('#categoriesPage')!;
    }

    async function selectCollection(
        categoriesPage: Element, label: string): Promise<Element> {
      categoriesPage.dispatchEvent(
          new CustomEvent<BackgroundCollection>('collection-select', {
            detail: {
              id: 'test',
              label,
              previewImageUrl: 'https://test.jpg',
              imageVerified: false,
            },
          }));
      await microtasksFinished();
      return customizeChromeApp.shadowRoot.querySelector('#themesPage')!;
    }

    async function openThemes(label: string): Promise<Element> {
      return selectCollection(await openCategories(), label);
    }

    // Makes every page taller than the app and returns the element that scrolls
    // them.
    function makePagesScrollable(): HTMLElement {
      const container =
          customizeChromeApp.shadowRoot.querySelector<HTMLElement>(
              '#container');
      assertTrue(!!container);
      customizeChromeApp.style.height = '700px';
      for (const page of container.children) {
        (page as HTMLElement).style.minHeight = '1400px';
      }
      return container;
    }

    test('header shows the side panel title', () => {
      assertEquals(loadTimeData.getString('title'), getHeaderTitle());
      assertFalse(!!getHeaderBackButton());
      const heading = getHeaderHeading();
      assertEquals('400', getComputedStyle(heading).fontWeight);
      // Announces the title of a subpage while focus stays on the back button.
      assertEquals('polite', heading.getAttribute('aria-live'));
    });

    test('header shows a decorative edit icon on the overview', () => {
      const icon = getHeaderIcon();
      assertTrue(!!icon);
      assertEquals('true', icon.getAttribute('aria-hidden'));
      const iconStyle = getComputedStyle(icon);
      assertTrue(iconStyle.webkitMaskImage.includes('icon_edit'));
      assertTrue(
          iconStyle.getPropertyValue('-webkit-mask-size').startsWith('20px'));
      // Colored like the title. The test page doesn't define the title color,
      // so set one.
      customizeChromeApp.style.setProperty(
          '--cr-primary-text-color', 'rgb(1, 2, 3)');
      assertEquals('rgb(1, 2, 3)', getComputedStyle(getHeaderHeading()).color);
      assertEquals('rgb(1, 2, 3)', iconStyle.backgroundColor);
      const appLeft = customizeChromeApp.getBoundingClientRect().left;
      const iconRect = icon.getBoundingClientRect();
      assertEquals(24, iconRect.width);
      assertEquals(24, iconRect.height);
      assertEquals(12, iconRect.left - appLeft);
      assertEquals(
          48, getHeaderHeading().getBoundingClientRect().left - appLeft);
    });

    test('content starts 16px below the header on each page', async () => {
      const root = customizeChromeApp.shadowRoot;
      function assertStartsBelowHeader(content: Element|null) {
        assertTrue(!!content);
        assertEquals(
            16,
            content.getBoundingClientRect().top -
                root.querySelector('#header')!.getBoundingClientRect().bottom);
      }

      // Marks the top of the card's content. On Android, this heading is hidden
      // and the theme snapshot takes its place.
      assertStartsBelowHeader(root.querySelector('#appearance > sp-heading'));

      const categoriesPage = await openCategories();
      assertStartsBelowHeader(
          categoriesPage.shadowRoot!.querySelector('.tile'));

      const themesPage = await selectCollection(categoriesPage, 'Test');
      assertStartsBelowHeader(
          themesPage.shadowRoot!.querySelector('#refreshDailyToggleContainer'));
    });

    test('close button stays in view when the title does not fit', () => {
      const heading = getHeaderHeading();
      const closeButton =
          customizeChromeApp.shadowRoot.querySelector('#closeButton');
      assertTrue(!!closeButton);

      customizeChromeApp.style.width = '100px';

      assertGT(heading.scrollWidth, heading.clientWidth);
      const closeButtonRect = closeButton.getBoundingClientRect();
      assertEquals(44, closeButtonRect.width);
      assertGE(
          customizeChromeApp.getBoundingClientRect().right,
          closeButtonRect.right);
    });

    test('header shows the heading of subpages', async () => {
      const categoriesPage = await openCategories();
      assertEquals(
          loadTimeData.getString('categoriesHeader'), getHeaderTitle());
      assertFalse(!!getHeaderIcon());
      const backButton = getHeaderBackButton();
      assertTrue(!!backButton);
      assertEquals(loadTimeData.getString('backButton'), backButton.ariaLabel);
      assertEquals(loadTimeData.getString('backButton'), backButton.title);
      // The back button is as large as the close button, keeping the title at
      // 48px like on the overview.
      const appLeft = customizeChromeApp.getBoundingClientRect().left;
      assertEquals(44, backButton.getBoundingClientRect().width);
      assertEquals(44, backButton.getBoundingClientRect().height);
      assertEquals(2, backButton.getBoundingClientRect().left - appLeft);
      assertEquals(
          48, getHeaderHeading().getBoundingClientRect().left - appLeft);
      const categoriesHeading =
          categoriesPage.shadowRoot!.querySelector<HTMLElement>('#heading');
      assertTrue(!!categoriesHeading);
      assertFalse(isVisible(categoriesHeading));

      const themesPage = await selectCollection(categoriesPage, 'Landscapes');
      assertEquals('Landscapes', getHeaderTitle());
      assertTrue(isVisible(getHeaderBackButton()));
      const themesHeading =
          themesPage.shadowRoot!.querySelector<HTMLElement>('#heading');
      assertTrue(!!themesHeading);
      assertFalse(isVisible(themesHeading));
    });

    test('header shows a title for a collection without label', async () => {
      await openThemes('');

      assertEquals(
          loadTimeData.getString('categoriesHeader'), getHeaderTitle());
    });

    test('header keeps the title on pages with their own heading', async () => {
      customizeChromeApp.shadowRoot
          .querySelector<HTMLElement>('#toolbarButton')!.click();
      await microtasksFinished();

      const toolbarPage =
          customizeChromeApp.shadowRoot.querySelector('#toolbarPage')!;
      assertTrue(toolbarPage.classList.contains('selected'));
      assertEquals(loadTimeData.getString('title'), getHeaderTitle());
      assertFalse(!!getHeaderBackButton());
      // The title stays where the overview has it.
      assertTrue(!!getHeaderIcon());
      assertEquals(
          48,
          getHeaderHeading().getBoundingClientRect().left -
              customizeChromeApp.getBoundingClientRect().left);
      const toolbarHeading = toolbarPage.shadowRoot!.querySelector('#heading');
      assertTrue(isVisible(toolbarHeading));
      assertTrue(
          isVisible(toolbarHeading!.shadowRoot!.querySelector('#backButton')));
    });

    test('header follows page changes from the browser', async () => {
      await openCategories();
      assertTrue(!!getHeaderBackButton());

      // Categories isn't available for this NTP, so the app goes back to the
      // overview.
      callbackRouter.attachedTabStateUpdated(NewTabPageType.kExtension);
      await callbackRouter.$.flushForTesting();

      assertTrue(
          customizeChromeApp.$.overviewPage.classList.contains('selected'));
      assertEquals(loadTimeData.getString('title'), getHeaderTitle());
      assertFalse(!!getHeaderBackButton());
      assertTrue(!!getHeaderIcon());
    });

    test('header back button goes back one page', async () => {
      const themesPage = await openThemes('Landscapes');
      const categoriesPage =
          customizeChromeApp.shadowRoot.querySelector('#categoriesPage')!;
      assertTrue(themesPage.classList.contains('selected'));

      getHeaderBackButton()!.click();
      await microtasksFinished();
      assertTrue(categoriesPage.classList.contains('selected'));
      assertEquals(
          loadTimeData.getString('categoriesHeader'), getHeaderTitle());
      assertTrue(!!getHeaderBackButton());

      getHeaderBackButton()!.click();
      await microtasksFinished();
      assertTrue(
          customizeChromeApp.$.overviewPage.classList.contains('selected'));
      assertEquals(loadTimeData.getString('title'), getHeaderTitle());
      assertFalse(!!getHeaderBackButton());
      assertTrue(!!getHeaderIcon());
    });

    test('opening a subpage focuses the header back button', async () => {
      const categoriesPage = await openCategories();
      assertEquals(getHeaderBackButton(), getDeepActiveElement());

      // Move the focus away to see that opening themes brings it back.
      getHeaderBackButton()!.blur();
      await selectCollection(categoriesPage, 'Landscapes');
      assertEquals(getHeaderBackButton(), getDeepActiveElement());

      getHeaderBackButton()!.blur();
      getHeaderBackButton()!.click();
      await microtasksFinished();
      assertEquals(getHeaderBackButton(), getDeepActiveElement());

      // Returning to overview moves focus back to the edit theme button.
      getHeaderBackButton()!.click();
      await microtasksFinished();
      assertEquals(
          customizeChromeApp.$.appearanceElement.$.editThemeButton,
          getDeepActiveElement());
    });

    test('opening a subpage scrolls it to the top', async () => {
      const container = makePagesScrollable();

      container.scrollTop = container.scrollHeight;
      assertGT(container.scrollTop, 0);
      const categoriesPage = await openCategories();
      assertEquals(0, container.scrollTop);

      container.scrollTop = container.scrollHeight;
      assertGT(container.scrollTop, 0);
      await selectCollection(categoriesPage, 'Landscapes');
      assertEquals(0, container.scrollTop);

      container.scrollTop = container.scrollHeight;
      assertGT(container.scrollTop, 0);
      getHeaderBackButton()!.click();
      await microtasksFinished();
      assertEquals(0, container.scrollTop);
    });

    test('returning to the overview scrolls it to the top', async () => {
      const container = makePagesScrollable();
      const overviewPage = customizeChromeApp.$.overviewPage;
      // Returning focuses the edit theme button, which only scrolls if the
      // button is out of view. This offset keeps it in view.
      const offset = 50;

      const categoriesPage = await openCategories();
      container.scrollTop = offset;
      assertGT(container.scrollTop, 0);
      getHeaderBackButton()!.click();
      await microtasksFinished();
      assertTrue(overviewPage.classList.contains('selected'));
      assertEquals(0, container.scrollTop);

      // Uploading an image returns to the overview, too.
      await openCategories();
      container.scrollTop = offset;
      assertGT(container.scrollTop, 0);
      categoriesPage.dispatchEvent(new Event('local-image-upload'));
      await microtasksFinished();
      assertTrue(overviewPage.classList.contains('selected'));
      assertEquals(0, container.scrollTop);
    });

    test('subpage header buttons stay in view with a long title', async () => {
      customizeChromeApp.style.width = '200px';

      const themesPage = await openThemes('x'.repeat(200));

      assertTrue(themesPage.classList.contains('selected'));
      const heading = getHeaderHeading();
      assertGT(heading.scrollWidth, heading.clientWidth);
      const appRect = customizeChromeApp.getBoundingClientRect();
      const backRect = getHeaderBackButton()!.getBoundingClientRect();
      const closeRect =
          customizeChromeApp.shadowRoot.querySelector('#closeButton')!
              .getBoundingClientRect();
      assertEquals(44, backRect.width);
      assertEquals(44, closeRect.width);
      assertGE(appRect.right, closeRect.right);
      assertGE(closeRect.left, backRect.right);
    });

    test('header is mirrored in RTL', async () => {
      const originalDir = document.documentElement.dir;
      document.documentElement.dir = 'rtl';
      try {
        const iconRect = getHeaderIcon()!.getBoundingClientRect();
        const overviewTitleRect = getHeaderHeading().getBoundingClientRect();
        const overviewCloseRect =
            customizeChromeApp.shadowRoot.querySelector('#closeButton')!
                .getBoundingClientRect();
        assertGE(iconRect.left, overviewTitleRect.right);
        assertGE(overviewTitleRect.left, overviewCloseRect.right);

        await openCategories();

        const backRect = getHeaderBackButton()!.getBoundingClientRect();
        const titleRect = getHeaderHeading().getBoundingClientRect();
        const closeRect =
            customizeChromeApp.shadowRoot.querySelector('#closeButton')!
                .getBoundingClientRect();
        assertGE(backRect.left, titleRect.right);
        assertGE(titleRect.left, closeRect.right);
      } finally {
        document.documentElement.dir = originalDir;
      }
    });

    test('header stays above the scrolling container', () => {
      const header =
          customizeChromeApp.shadowRoot.querySelector<HTMLElement>('#header');
      const container =
          customizeChromeApp.shadowRoot.querySelector<HTMLElement>(
              '#container');
      assertTrue(!!header);
      assertTrue(!!container);
      // Make the content taller than the app.
      customizeChromeApp.style.height = '300px';
      customizeChromeApp.$.overviewPage.style.minHeight = '600px';

      container.scrollTop = container.scrollHeight;

      assertGT(container.scrollTop, 0);
      const appRect = customizeChromeApp.getBoundingClientRect();
      const headerRect = header.getBoundingClientRect();
      assertEquals(appRect.top, headerRect.top);
      assertEquals(appRect.width, headerRect.width);
      assertEquals(appRect.bottom, container.getBoundingClientRect().bottom);
    });

    test('clicking close button closes the side panel', () => {
      const closeButton =
          customizeChromeApp.shadowRoot.querySelector<HTMLElement>(
              '#closeButton');
      assertTrue(!!closeButton);
      assertEquals(loadTimeData.getString('close'), closeButton.ariaLabel);

      closeButton.click();

      assertEquals(1, handler.getCallCount('closeSidePanel'));
    });
  });

  suite('ExtensionCard', () => {
    suiteSetup(() => {
      loadTimeData.overrideValues({
        'extensionsCardEnabled': true,
      });
    });

    test('clicking "coupon" card opens Chrome Web Store category page', () => {
      const button = customizeChromeApp.shadowRoot.querySelector<HTMLElement>(
          '#couponsButton');
      assertTrue(!!button);
      button.click();
      assertEquals(1, handler.getCallCount('openChromeWebStoreCategoryPage'));
    });

    test(
        'clicking "writing" card opens Chrome Web Store collection page',
        () => {
          const button =
              customizeChromeApp.shadowRoot.querySelector<HTMLElement>(
                  '#writingButton');
          assertTrue(!!button);
          button.click();
          assertEquals(
              1, handler.getCallCount('openChromeWebStoreCollectionPage'));
        });

    test(
        'clicking "productivity" card opens Chrome Web Store category page',
        () => {
          const button =
              customizeChromeApp.shadowRoot.querySelector<HTMLElement>(
                  '#productivityButton');
          assertTrue(!!button);
          button.click();
          assertEquals(
              1, handler.getCallCount('openChromeWebStoreCategoryPage'));
        });

    test(
        'clicking Chrome Web Store link opens Chrome Web Store home page',
        () => {
          const button =
              customizeChromeApp.shadowRoot.querySelector<HTMLElement>(
                  '#chromeWebstoreLink');
          assertTrue(!!button);
          button.click();
          assertEquals(1, handler.getCallCount('openChromeWebStoreHomePage'));
        });
  });

  [true, false].forEach((flagEnabled) => {
    suite(`ExtensionCardEnabled_${flagEnabled}`, () => {
      suiteSetup(() => {
        loadTimeData.overrideValues({
          'extensionsCardEnabled': flagEnabled,
        });
      });

      test(`extension card does ${flagEnabled ? '' : 'not '}show`, () => {
        assertEquals(
            !!customizeChromeApp.shadowRoot.querySelector('#extensions'),
            flagEnabled);
      });
    });
  });

  test('source tab type should update the cards', async () => {
    const idsControlledByIsSourceTabFirstPartyNtp = [
      '#shortcuts',
      '#modules',
      '#categoriesPage',
      '#themesPage',
      '#wallpaperSearchPage',
    ];

    const idsNotControlledByIsSourceTabFirstPartyNtp = [
      '#container',
      '#overviewPage',
      '#appearance',
      '#appearanceElement',
      '#toolbarButton',
      '#extensions',
      '#buttonContainer',
    ];

    const newTabPageTypes = [
      NewTabPageType.kFirstPartyWebUI,
      NewTabPageType.kThirdPartyWebUI,
      NewTabPageType.kThirdPartyRemote,
      NewTabPageType.kExtension,
      NewTabPageType.kIncognito,
      NewTabPageType.kGuestMode,
      NewTabPageType.kNone,
    ];

    const checkIdsVisibility = (sourceTabType: NewTabPageType) => {
      idsControlledByIsSourceTabFirstPartyNtp.forEach(id => {
        assertEquals(
            sourceTabType === NewTabPageType.kFirstPartyWebUI,
            !!customizeChromeApp.shadowRoot.querySelector(id));
      });
      idsNotControlledByIsSourceTabFirstPartyNtp.forEach(
          id => assertTrue(!!customizeChromeApp.shadowRoot.querySelector(id)));
    };

    await newTabPageTypes.forEach(async t => {
      callbackRouter.attachedTabStateUpdated(t);
      await microtasksFinished();
      checkIdsVisibility(t);
    });
  });

  suite('PageTransitions', () => {
    suiteSetup(() => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      installToolbarHandlerMock();
    });

    test(
        'page transitions back to overview if not supported by non first party',
        async () => {
          // start on the overview page
          assertTrue(
              customizeChromeApp.$.overviewPage.classList.contains('selected'));
          assertEquals(document.body, document.activeElement);

          // Send event for edit theme being clicked.
          customizeChromeApp.$.appearanceElement.dispatchEvent(
              new Event('edit-theme-click'));
          await microtasksFinished();

          // Current page should now be categories.
          const categoriesPage =
              customizeChromeApp.shadowRoot.querySelector('#categoriesPage');
          assertTrue(!!categoriesPage);
          assertTrue(categoriesPage.classList.contains('selected'));
          assertEquals(customizeChromeApp, document.activeElement);

          callbackRouter.attachedTabStateUpdated(NewTabPageType.kExtension);
          callbackRouter.setThemeEditable(false);
          await microtasksFinished();

          assertTrue(
              customizeChromeApp.$.overviewPage.classList.contains('selected'));
          assertEquals(document.body, document.activeElement);
        });

    test(
        'page does not transition back to overview if supported by non first ' +
            'party',
        async () => {
          assertTrue(
              !!customizeChromeApp.shadowRoot.querySelector('#toolbarButton'));

          // Send event for toolbar button being clicked.
          customizeChromeApp.shadowRoot
              .querySelector<HTMLElement>('#toolbarButton')!.click();
          await microtasksFinished();
          // Current page should now be toolbar.
          assertTrue(
              customizeChromeApp.shadowRoot.querySelector('#toolbarPage')!
                  .classList.contains('selected'));

          callbackRouter.attachedTabStateUpdated(NewTabPageType.kExtension);
          await microtasksFinished();

          // Current page should now be toolbar.
          assertTrue(
              customizeChromeApp.shadowRoot.querySelector('#toolbarPage')!
                  .classList.contains('selected'));
        });
  });

  suite('Footer', () => {
    suiteSetup(() => {
      loadTimeData.overrideValues({
        'footerEnabled': true,
      });
    });

    ([
      [
        NewTabPageType.kFirstPartyWebUI,
        {canBeShown: false, enabledByPolicy: false},
        false,
        'hidden when no notice can be shown (unmanaged browser)',
      ],
      [
        NewTabPageType.kFirstPartyWebUI,
        {canBeShown: true, enabledByPolicy: false},
        true,
        'visible when the management notice can be shown',
      ],
      [
        NewTabPageType.kFirstPartyWebUI,
        {canBeShown: true, enabledByPolicy: true},
        true,
        'visible when enterprise badge is showing and enforced by policy',
      ],
      [
        NewTabPageType.kExtension,
        {canBeShown: false, enabledByPolicy: false},
        true,
        'visible when extension notice is showing',
      ],
      [
        NewTabPageType.kExtension,
        {canBeShown: true, enabledByPolicy: false},
        true,
        'visible when both notices are showing',
      ],
    ] as Array<[NewTabPageType, ManagementNoticeState, boolean, string]>)
        .forEach(([tabType, managementState, expected, description]) => {
          test(`toggle should be ${description}`, async () => {
            await Promise.all([
              handler.whenCalled('updateFooterSettings'),
              handler.whenCalled('updateAttachedTabState'),
            ]);
            callbackRouter.setFooterSettings(true, true, managementState);
            callbackRouter.attachedTabStateUpdated(tabType);
            await callbackRouter.$.flushForTesting();
            assertEquals(
                expected,
                !!customizeChromeApp.shadowRoot.querySelector('#footer'));
          });
        });

    ([
      [
        false,
        true,
        'visible with extension notice shown but extension policy disabled',
      ],
      [
        true,
        true,
        'visible with extension notice shown but extension policy disabled',
      ],
    ] as Array<[boolean, boolean, string]>)
        .forEach(([extensionPolicyEnabled, expected, description]) => {
          test(`toogle should be ${description}`, async () => {
            await Promise.all([
              handler.whenCalled('updateFooterSettings'),
              handler.whenCalled('updateAttachedTabState'),
            ]);
            callbackRouter.setFooterSettings(
                true, extensionPolicyEnabled,
                {canBeShown: true, enabledByPolicy: false});
            callbackRouter.attachedTabStateUpdated(NewTabPageType.kExtension);
            await callbackRouter.$.flushForTesting();
            assertEquals(
                expected,
                !!customizeChromeApp.shadowRoot.querySelector('#footer'));
          });
        });
  });

  suite('PresetsCardDisabled', () => {
    let origWidgetPlatformEnabled: boolean;

    suiteSetup(() => {
      origWidgetPlatformEnabled =
          loadTimeData.getBoolean('widgetPlatformEnabled');
      loadTimeData.overrideValues({
        'widgetPlatformEnabled': false,
      });
    });

    suiteTeardown(() => {
      loadTimeData.overrideValues({
        'widgetPlatformEnabled': origWidgetPlatformEnabled,
      });
    });

    test(
        'presets card does not show when widgetPlatformEnabled is false',
        async () => {
          callbackRouter.attachedTabStateUpdated(
              NewTabPageType.kFirstPartyWebUI);
          await callbackRouter.$.flushForTesting();
          await microtasksFinished();
          assertFalse(
              !!customizeChromeApp.shadowRoot.querySelector('#presets'));
        });
  });

  suite('PresetsCardEnabled', () => {
    let origWidgetPlatformEnabled: boolean;
    let origModulesEnabled: boolean;
    let widgetPlatformHandler: TestMock<WidgetPlatformPageHandlerRemote>;

    suiteSetup(() => {
      origWidgetPlatformEnabled =
          loadTimeData.getBoolean('widgetPlatformEnabled');
      origModulesEnabled = loadTimeData.getBoolean('modulesEnabled');
      loadTimeData.overrideValues({
        'widgetPlatformEnabled': true,
        'modulesEnabled': true,
      });
      widgetPlatformHandler = installMock(
          WidgetPlatformPageHandlerRemote,
          (mock: WidgetPlatformPageHandlerRemote) => {
            const {instance} =
                widgetPlatformBrowserProxyFactory.createForTest(mock);
            widgetPlatformBrowserProxyFactory.setInstance(instance);
          });
    });

    teardown(() => {
      widgetPlatformHandler.reset();
    });

    suiteTeardown(() => {
      loadTimeData.overrideValues({
        'widgetPlatformEnabled': origWidgetPlatformEnabled,
        'modulesEnabled': origModulesEnabled,
      });
    });

    test(
        'mounts presets card between shortcuts and cards on first-party NTP',
        async () => {
          assertFalse(
              !!customizeChromeApp.shadowRoot.querySelector('#presets'));
          assertEquals(
              0,
              widgetPlatformHandler.getCallCount('updateWidgetPlatformState'));
          assertEquals(
              0, widgetPlatformHandler.getCallCount('updatePresetDetails'));

          callbackRouter.attachedTabStateUpdated(
              NewTabPageType.kFirstPartyWebUI);
          await callbackRouter.$.flushForTesting();
          await microtasksFinished();

          const shortcuts =
              customizeChromeApp.shadowRoot.querySelector('#shortcuts');
          const presets =
              customizeChromeApp.shadowRoot.querySelector('#presets');
          const modules =
              customizeChromeApp.shadowRoot.querySelector('#modules');
          assertTrue(!!shortcuts);
          assertTrue(!!presets);
          assertTrue(!!modules);
          assertTrue(!!presets.querySelector('customize-chrome-presets'));
          assertTrue(
              !!(shortcuts.compareDocumentPosition(presets) &
                 Node.DOCUMENT_POSITION_FOLLOWING));
          assertTrue(
              !!(presets.compareDocumentPosition(modules) &
                 Node.DOCUMENT_POSITION_FOLLOWING));
        });

    test('shows presets card only on first-party NTP', async () => {
      const newTabPageTypes = [
        NewTabPageType.kFirstPartyWebUI,
        NewTabPageType.kExtension,
        NewTabPageType.kFirstPartyWebUI,
      ];

      for (const t of newTabPageTypes) {
        callbackRouter.attachedTabStateUpdated(t);
        await callbackRouter.$.flushForTesting();
        await microtasksFinished();
        assertEquals(
            t === NewTabPageType.kFirstPartyWebUI,
            !!customizeChromeApp.shadowRoot.querySelector('#presets'));
      }
    });

    test(
        'scrollToSection kPresets switches from subpage to overview before ' +
            'scrolling',
        async () => {
          callbackRouter.attachedTabStateUpdated(
              NewTabPageType.kFirstPartyWebUI);
          await callbackRouter.$.flushForTesting();
          await microtasksFinished();

          const presets =
              customizeChromeApp.shadowRoot.querySelector('#presets');
          assertTrue(!!presets);
          let overviewSelectedAtScroll = false;
          let scrollCount = 0;
          presets.scrollIntoView = () => {
            scrollCount++;
            overviewSelectedAtScroll =
                customizeChromeApp.$.overviewPage.classList.contains(
                    'selected');
          };

          customizeChromeApp.$.appearanceElement.dispatchEvent(
              new Event('edit-theme-click'));
          await microtasksFinished();
          assertFalse(
              customizeChromeApp.$.overviewPage.classList.contains('selected'));

          callbackRouter.scrollToSection(CustomizeChromeSection.kPresets);
          await callbackRouter.$.flushForTesting();
          await microtasksFinished();

          assertEquals(1, scrollCount);
          assertTrue(overviewSelectedAtScroll);
          assertTrue(
              customizeChromeApp.$.overviewPage.classList.contains('selected'));
        });

    test(
        'scrollToSection kPresets waits for render after ' +
            'attachedTabStateUpdated',
        async () => {
          const origScrollIntoView = Element.prototype.scrollIntoView;
          const scrolledElements: Element[] = [];
          Element.prototype.scrollIntoView = function(this: Element) {
            scrolledElements.push(this);
          };
          try {
            assertFalse(
                !!customizeChromeApp.shadowRoot.querySelector('#presets'));
            callbackRouter.attachedTabStateUpdated(
                NewTabPageType.kFirstPartyWebUI);
            callbackRouter.scrollToSection(CustomizeChromeSection.kPresets);
            await callbackRouter.$.flushForTesting();
            await microtasksFinished();

            const presets =
                customizeChromeApp.shadowRoot.querySelector('#presets');
            assertTrue(!!presets);
            assertEquals(1, scrolledElements.length);
            assertEquals(presets, scrolledElements[0]);
          } finally {
            Element.prototype.scrollIntoView = origScrollIntoView;
          }
        });

    test(
        'later scrollToSection supersedes an earlier in-flight scroll',
        async () => {
          callbackRouter.attachedTabStateUpdated(
              NewTabPageType.kFirstPartyWebUI);
          await callbackRouter.$.flushForTesting();
          await microtasksFinished();

          const presets =
              customizeChromeApp.shadowRoot.querySelector('#presets');
          const modules =
              customizeChromeApp.shadowRoot.querySelector('#modules');
          assertTrue(!!presets);
          assertTrue(!!modules);

          const scrolledElements: Element[] = [];
          presets.scrollIntoView = () => scrolledElements.push(presets);
          modules.scrollIntoView = () => scrolledElements.push(modules);

          callbackRouter.scrollToSection(CustomizeChromeSection.kPresets);
          callbackRouter.scrollToSection(CustomizeChromeSection.kModules);
          await callbackRouter.$.flushForTesting();
          await microtasksFinished();

          assertEquals(1, scrolledElements.length);
          assertEquals(modules, scrolledElements[0]);
        });
  });

  suite('AgentsCustomizationDisabled', () => {
    let origAgentsCustomizationEnabled: boolean;

    suiteSetup(() => {
      origAgentsCustomizationEnabled =
          loadTimeData.getBoolean('agentsCustomizationEnabled');
      loadTimeData.overrideValues({agentsCustomizationEnabled: false});
    });

    suiteTeardown(() => {
      loadTimeData.overrideValues(
          {agentsCustomizationEnabled: origAgentsCustomizationEnabled});
    });

    test('hides agents button and subpage when disabled', () => {
      assertFalse(
          !!customizeChromeApp.shadowRoot.querySelector('#agentsButton'));
      assertFalse(!!customizeChromeApp.shadowRoot.querySelector('#agentsPage'));
    });
  });

  suite('AgentsCustomizationEnabled', () => {
    let origAgentsCustomizationEnabled: boolean;

    suiteSetup(() => {
      origAgentsCustomizationEnabled =
          loadTimeData.getBoolean('agentsCustomizationEnabled');
      loadTimeData.overrideValues({agentsCustomizationEnabled: true});
      installToolbarHandlerMock();
    });

    suiteTeardown(() => {
      loadTimeData.overrideValues(
          {agentsCustomizationEnabled: origAgentsCustomizationEnabled});
    });

    test(
        'renders agents button immediately after toolbar button and navigates',
        async () => {
          const toolbarButton =
              customizeChromeApp.shadowRoot.querySelector<HTMLElement>(
                  '#toolbarButton');
          const agentsButton =
              customizeChromeApp.shadowRoot.querySelector<HTMLElement>(
                  '#agentsButton');
          const agentsPage =
              customizeChromeApp.shadowRoot.querySelector('#agentsPage');
          assertTrue(!!toolbarButton);
          assertTrue(!!agentsButton);
          assertTrue(!!agentsPage);

          // Agents button follows Toolbar button with a separator between them.
          assertTrue(
              !!(toolbarButton.compareDocumentPosition(agentsButton) &
                 Node.DOCUMENT_POSITION_FOLLOWING));
          assertEquals('HR', toolbarButton.nextElementSibling?.tagName);
          assertEquals(
              agentsButton,
              toolbarButton.nextElementSibling?.nextElementSibling);

          // Clicking #agentsButton opens #agentsPage and focuses its back
          // button.
          agentsButton.click();
          await microtasksFinished();
          assertTrue(agentsPage.classList.contains('selected'));
          assertEquals(
              agentsPage.shadowRoot!.querySelector('#heading')!.shadowRoot!
                  .querySelector('#backButton'),
              getDeepActiveElement());

          // Agents subpage stays open on non-first-party NTPs and regular tabs.
          callbackRouter.attachedTabStateUpdated(NewTabPageType.kExtension);
          await microtasksFinished();
          assertTrue(agentsPage.classList.contains('selected'));

          callbackRouter.attachedTabStateUpdated(NewTabPageType.kNone);
          await microtasksFinished();
          assertTrue(agentsPage.classList.contains('selected'));

          // Clicking back returns to overview and focuses #agentsButton.
          agentsPage.dispatchEvent(new Event('back-click'));
          await microtasksFinished();
          assertTrue(
              customizeChromeApp.$.overviewPage.classList.contains('selected'));
          assertEquals(agentsButton, getDeepActiveElement());
        });

    test('keeps side panel header title when agents page is open', async () => {
      const origSidePanelHeaderEnabled =
          loadTimeData.getBoolean('sidePanelHeaderEnabled');
      loadTimeData.overrideValues({sidePanelHeaderEnabled: true});
      try {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        const app = document.createElement('customize-chrome-app');
        document.body.appendChild(app);
        await microtasksFinished();

        app.shadowRoot.querySelector<HTMLElement>('#agentsButton')!.click();
        await microtasksFinished();

        const agentsPage = app.shadowRoot.querySelector('#agentsPage')!;
        assertTrue(agentsPage.classList.contains('selected'));
        const heading =
            app.shadowRoot.querySelector<HTMLElement>('#header h1')!;
        assertEquals(
            loadTimeData.getString('title'), heading.textContent.trim());
        assertFalse(!!app.shadowRoot.querySelector('#header #backButton'));
      } finally {
        loadTimeData.overrideValues(
            {sidePanelHeaderEnabled: origSidePanelHeaderEnabled});
      }
    });
  });
});
