// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://customize-chrome-side-panel.top-chrome/theme_snapshot.js';

import type {CustomizeChromePageRemote, Theme} from 'chrome://customize-chrome-side-panel.top-chrome/customize_chrome.mojom-webui.js';
import {browserProxyFactory, CustomizeChromePageHandlerRemote} from 'chrome://customize-chrome-side-panel.top-chrome/customize_chrome.mojom-webui.js';
import type {ThemeSnapshotElement} from 'chrome://customize-chrome-side-panel.top-chrome/theme_snapshot.js';
import {CustomizeThemeType} from 'chrome://customize-chrome-side-panel.top-chrome/theme_snapshot.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertGT, assertLE, assertLT, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {$$, createBackgroundImage, createTheme, installMock} from './test_support.js';

suite('ThemeSnapshotTest', () => {
  let themeSnapshotElement: ThemeSnapshotElement;
  let callbackRouterRemote: CustomizeChromePageRemote;
  let handler: TestMock<CustomizeChromePageHandlerRemote>;

  suiteSetup(() => {
    loadTimeData.overrideValues({customizeChromeRefresh: ''});
    document.documentElement.removeAttribute('customize-chrome-refresh');
  });

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = installMock(
        CustomizeChromePageHandlerRemote,
        (mock: CustomizeChromePageHandlerRemote) => {
          const {instance, remote} = browserProxyFactory.createForTest(mock);
          browserProxyFactory.setInstance(instance);
          callbackRouterRemote = remote;
        });
  });

  async function createThemeSnapshotElement(): Promise<void> {
    handler.setResultFor('updateTheme', Promise.resolve({
      theme: null,
    }));
    themeSnapshotElement =
        document.createElement('customize-chrome-theme-snapshot');
    document.body.appendChild(themeSnapshotElement);
    await handler.whenCalled('updateTheme');
  }

  test('setting theme updates theme snapshot', async () => {
    // Arrange.
    createThemeSnapshotElement();
    const theme = createTheme();
    theme.backgroundImage = createBackgroundImage('chrome://theme/foo');
    theme.backgroundImage.title = 'foo';

    // Act.
    callbackRouterRemote.setTheme(theme);
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    // Assert.
    assertEquals(1, handler.getCallCount('updateTheme'));
    const page =
        themeSnapshotElement.shadowRoot.querySelector('.snapshot-container');
    assertTrue(!!page);
    assertEquals(
        CustomizeThemeType.CUSTOM_THEME, page.getAttribute('theme-type'));
    assertEquals(
        'foo',
        $$(themeSnapshotElement,
           '.snapshot-container #customThemeTitle')!.textContent.trim());
    assertEquals(
        'chrome://theme/foo',
        $$<HTMLImageElement>(
            themeSnapshotElement, '.snapshot-container img')!.src);
  });

  test('default chrome updates theme snapshot', async () => {
    // Arrange.
    createThemeSnapshotElement();
    const theme = createTheme();
    theme.backgroundColor = {value: 4279522202};

    // Act.
    callbackRouterRemote.setTheme(theme);
    await callbackRouterRemote.$.flushForTesting();

    // Assert.
    assertEquals(1, handler.getCallCount('updateTheme'));
    const page =
        themeSnapshotElement.shadowRoot.querySelector('.snapshot-container');
    assertTrue(!!page);
    assertEquals(
        CustomizeThemeType.CLASSIC_CHROME, page.getAttribute('theme-type'));
    assertEquals(
        'Default Chrome',
        $$(themeSnapshotElement,
           '.snapshot-container #classicChromeThemeTitle')!.textContent.trim());
  });

  test('uploading a background updates theme snapshot', async () => {
    // Arrange.
    createThemeSnapshotElement();
    const theme = createTheme();
    theme.backgroundImage = createBackgroundImage('chrome://theme/foo');
    theme.backgroundImage.isUploadedImage = true;

    // Act.
    callbackRouterRemote.setTheme(theme);
    await callbackRouterRemote.$.flushForTesting();

    // Assert.
    assertEquals(1, handler.getCallCount('updateTheme'));
    const page =
        themeSnapshotElement.shadowRoot.querySelector('.snapshot-container');
    assertTrue(!!page);
    assertEquals(
        CustomizeThemeType.UPLOADED_IMAGE, page.getAttribute('theme-type'));
    assertEquals(
        'Uploaded image',
        $$(themeSnapshotElement,
           '.snapshot-container #uploadedThemeTitle')!.textContent.trim());
  });

  async function assertClassicChromeSnapshotImage(
      organizerPanelEnabled: boolean, expectedHref: string): Promise<void> {
    const originalOrganizerPanelEnabled =
        loadTimeData.getBoolean('organizerPanelEnabled');
    loadTimeData.overrideValues({organizerPanelEnabled});
    try {
      await createThemeSnapshotElement();
      const theme = createTheme();

      callbackRouterRemote.setTheme(theme);
      await callbackRouterRemote.$.flushForTesting();

      assertEquals(1, handler.getCallCount('updateTheme'));
      const page =
          themeSnapshotElement.shadowRoot.querySelector('.snapshot-container');
      assertTrue(!!page);
      assertEquals(
          CustomizeThemeType.CLASSIC_CHROME, page.getAttribute('theme-type'));
      assertEquals(
          $$<SVGUseElement>(
              themeSnapshotElement,
              '#classicChromeBackground svg use')!.href.baseVal,
          expectedHref);
    } finally {
      loadTimeData.overrideValues(
          {organizerPanelEnabled: originalOrganizerPanelEnabled});
    }
  }

  test('classic chrome snapshot shows correct image', async () => {
    await assertClassicChromeSnapshotImage(
        false, 'icons/mini_new_tab_page.svg#miniNewTabPage');
  });

  test('classic chrome snapshot shows organizer panel image', async () => {
    await assertClassicChromeSnapshotImage(
        true,
        'icons/mini_new_tab_page_organizer_panel.svg#EXPORT_miniNewTabPage');
  });

  test(
      'clicking classic chrome snapshot creates edit-theme-click event',
      async () => {
        // Arrange.
        createThemeSnapshotElement();
        const theme = createTheme();
        callbackRouterRemote.setTheme(theme);
        await callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        let clicked = false;
        themeSnapshotElement.addEventListener(
            'edit-theme-click', () => clicked = true);
        // Act
        $$<HTMLElement>(
            themeSnapshotElement,
            '.snapshot-container #classicChromeBackground')!.click();
        // Assert
        assertTrue(clicked);
      });

  test(
      'clicking custom theme snapshot creates edit-theme-click event',
      async () => {
        // Arrange.
        createThemeSnapshotElement();
        const theme = createTheme();
        theme.backgroundImage = createBackgroundImage('chrome://theme/foo');
        theme.backgroundImage.title = 'foo';
        callbackRouterRemote.setTheme(theme);
        await callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        let clicked = false;
        themeSnapshotElement.addEventListener(
            'edit-theme-click', () => clicked = true);
        // Act
        $$<HTMLElement>(
            themeSnapshotElement,
            '.snapshot-container #customThemeImageBackground')!.click();
        // Assert
        assertTrue(clicked);
      });

  test(
      'clicking uploaded snapshot creates edit-theme-click event', async () => {
        // Arrange.
        createThemeSnapshotElement();
        const theme = createTheme();
        theme.backgroundImage = createBackgroundImage('chrome://theme/foo');
        theme.backgroundImage.isUploadedImage = true;
        callbackRouterRemote.setTheme(theme);
        await callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        let clicked = false;
        themeSnapshotElement.addEventListener(
            'edit-theme-click', () => clicked = true);
        // Act
        $$<HTMLElement>(
            themeSnapshotElement,
            '.snapshot-container #uploadedThemeImageBackground')!.click();
        // Assert
        assertTrue(clicked);
      });

  async function createSnapshotWithTheme(theme: Theme) {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    createThemeSnapshotElement();
    callbackRouterRemote.setTheme(theme);
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
  }

  function createImageTheme(isUploadedImage: boolean): Theme {
    const theme = createTheme();
    theme.backgroundImage = createBackgroundImage('chrome://theme/foo');
    theme.backgroundImage.title = 'foo';
    theme.backgroundImage.isUploadedImage = isUploadedImage;
    return theme;
  }

  function getThemeTitles(): NodeListOf<HTMLElement> {
    return themeSnapshotElement.shadowRoot.querySelectorAll<HTMLElement>(
        '.theme-title');
  }

  function getOnlyThemeTitle(): HTMLElement {
    const titles = getThemeTitles();
    assertEquals(1, titles.length);
    return titles[0]!;
  }

  test('theme title is outside the snapshot background', async () => {
    const themes =
        [createTheme(), createImageTheme(false), createImageTheme(true)];
    for (const theme of themes) {
      await createSnapshotWithTheme(theme);

      assertEquals(
          $$(themeSnapshotElement, '.snapshot-container'),
          getOnlyThemeTitle().parentElement);
    }
  });

  suite('CustomizeChromeRefresh', () => {
    suiteSetup(() => {
      loadTimeData.overrideValues(
          {customizeChromeRefresh: 'customize-chrome-refresh'});
      document.documentElement.setAttribute('customize-chrome-refresh', '');
    });

    suiteTeardown(() => {
      loadTimeData.overrideValues({customizeChromeRefresh: ''});
      document.documentElement.removeAttribute('customize-chrome-refresh');
    });

    // The title must sit inside the snapshot background, below the preview.
    function assertTitleInsideBackground(
        backgroundId: string, expectedTitle: string) {
      const background =
          $$<HTMLElement>(themeSnapshotElement, `#${backgroundId}`)!;
      const title = getOnlyThemeTitle();
      assertEquals(background, title.parentElement);
      assertEquals(expectedTitle, title.textContent.trim());
      const previewRect =
          background.querySelector('img, svg')!.getBoundingClientRect();
      const titleRect = title.getBoundingClientRect();
      assertGT(titleRect.top, previewRect.bottom);
      assertLT(titleRect.bottom, background.getBoundingClientRect().bottom);
    }

    test('classic chrome title is inside the snapshot', async () => {
      await createSnapshotWithTheme(createTheme());

      assertTitleInsideBackground('classicChromeBackground', 'Default Chrome');
    });

    test('custom theme title is inside the snapshot', async () => {
      await createSnapshotWithTheme(createImageTheme(false));

      assertTitleInsideBackground('customThemeImageBackground', 'foo');
    });

    test('uploaded image title is inside the snapshot', async () => {
      await createSnapshotWithTheme(createImageTheme(true));

      assertTitleInsideBackground(
          'uploadedThemeImageBackground', 'Uploaded image');
    });

    test('custom theme without a title has no theme title', async () => {
      const theme = createImageTheme(false);
      theme.backgroundImage!.title = '';
      await createSnapshotWithTheme(theme);

      assertEquals(0, getThemeTitles().length);
    });

    test('long theme title wraps inside the snapshot', async () => {
      const theme = createImageTheme(false);
      theme.backgroundImage!.title = 'A'.repeat(100);
      await createSnapshotWithTheme(theme);
      themeSnapshotElement.style.width = '320px';

      const backgroundRect =
          $$(themeSnapshotElement, '#customThemeImageBackground')!
              .getBoundingClientRect();
      const title = getOnlyThemeTitle();
      const titleRect = title.getBoundingClientRect();
      assertLE(backgroundRect.left, titleRect.left);
      assertLE(titleRect.right, backgroundRect.right);
      assertLE(title.scrollWidth, title.clientWidth);
    });

    test(
        'clicking the theme title creates edit-theme-click event', async () => {
          await createSnapshotWithTheme(createTheme());
          let clicked = false;
          themeSnapshotElement.addEventListener(
              'edit-theme-click', () => clicked = true);

          getOnlyThemeTitle().click();

          assertTrue(clicked);
        });
  });
});
