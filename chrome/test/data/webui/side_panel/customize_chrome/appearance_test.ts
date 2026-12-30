// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://customize-chrome-side-panel.top-chrome/appearance.js';

import type {AppearanceElement} from 'chrome://customize-chrome-side-panel.top-chrome/appearance.js';
import {CustomizeChromeAction} from 'chrome://customize-chrome-side-panel.top-chrome/common.js';
import type {CustomizeChromePageRemote} from 'chrome://customize-chrome-side-panel.top-chrome/customize_chrome.mojom-webui.js';
import {browserProxyFactory, CustomizeChromePageHandlerRemote, NewTabPageType} from 'chrome://customize-chrome-side-panel.top-chrome/customize_chrome.mojom-webui.js';
import type {HoverButtonElement} from 'chrome://customize-chrome-side-panel.top-chrome/hover_button.js';
import type {ManagedDialogElement} from 'chrome://resources/cr_components/managed_dialog/managed_dialog.js';
import type {CrA11yAnnouncerMessagesSentEvent} from 'chrome://resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {$$, assertNotStyle, assertStyle, createBackgroundImage, createTheme, createThirdPartyThemeInfo, dragToggle, installMock} from './test_support.js';

const newTabPageTypes = [
  NewTabPageType.kFirstPartyWebUI,
  NewTabPageType.kThirdPartyWebUI,
  NewTabPageType.kThirdPartyRemote,
  NewTabPageType.kExtension,
  NewTabPageType.kIncognito,
  NewTabPageType.kGuestMode,
  NewTabPageType.kNone,
];

suite('AppearanceTest', () => {
  let appearanceElement: AppearanceElement;
  let callbackRouterRemote: CustomizeChromePageRemote;
  let handler: TestMock<CustomizeChromePageHandlerRemote>;
  let metrics: MetricsTracker;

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
    metrics = fakeMetricsPrivate();
    appearanceElement = document.createElement('customize-chrome-appearance');
    document.body.appendChild(appearanceElement);
  });

  function getClassicChromeButton(): HTMLElement {
    return $$<HTMLElement>(appearanceElement, '#setClassicChromeButton')!;
  }

  // The test page doesn't load the color tokens, so this sets stand-ins.
  // Callers remove them with removeSwatchColorTokens().
  async function showDefaultColorSwatch(): Promise<HTMLElement> {
    const style = document.documentElement.style;
    style.setProperty(
        '--color-theme-color-picker-option-background', 'rgb(4, 5, 6)');
    style.setProperty('--color-sys-surface-container-highest', 'rgb(1, 2, 3)');
    style.setProperty('--color-sys-surface-container-lowest', 'rgb(7, 8, 9)');
    style.setProperty('--cr-focus-outline-color', 'rgb(10, 11, 12)');
    callbackRouterRemote.setTheme(createTheme());
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
    assertNotStyle(appearanceElement.$.chromeColors, 'display', 'none');
    return $$<HTMLElement>(appearanceElement.$.chromeColors, '#defaultColor')!;
  }

  function removeSwatchColorTokens() {
    const style = document.documentElement.style;
    style.removeProperty('--color-theme-color-picker-option-background');
    style.removeProperty('--color-sys-surface-container-highest');
    style.removeProperty('--color-sys-surface-container-lowest');
    style.removeProperty('--cr-focus-outline-color');
  }

  function getCustomColorSwatch(): SVGElement {
    const customColor =
        $$<HTMLElement>(appearanceElement.$.chromeColors, '#customColor')!;
    return customColor.shadowRoot!.querySelector('svg')!;
  }

  test('color swatches keep the tile and have no border', async () => {
    try {
      const swatch = await showDefaultColorSwatch();
      assertStyle(swatch, 'background-color', 'rgb(4, 5, 6)');
      const svg = swatch.shadowRoot!.querySelector('svg')!;
      assertStyle(svg, 'border-top-style', 'none');
      assertStyle(svg, '--cr-theme-color-swatch-focus-outline', '');
      assertStyle(
          getCustomColorSwatch(), 'background-color', 'rgba(0, 0, 0, 0)');
    } finally {
      removeSwatchColorTokens();
    }
  });

  test(
      'follow device colors title keeps desktop typography with refresh',
      () => {
        // Stands in for .sp-card in app.css, which the text inherits from.
        appearanceElement.style.fontSize = '12px';
        appearanceElement.style.fontWeight = '500';
        appearanceElement.style.lineHeight = '16px';
        document.documentElement.setAttribute('customize-chrome-refresh', '');
        try {
          const title = $$(appearanceElement, '#followThemeToggleTitle')!;
          assertStyle(title, 'font-size', '12px');
          assertStyle(title, 'font-weight', '500');
          assertStyle(title, 'line-height', '16px');
        } finally {
          document.documentElement.removeAttribute('customize-chrome-refresh');
        }
      });

  test('appearance edit button creates event', async () => {
    const eventPromise = eventToPromise('edit-theme-click', appearanceElement);
    appearanceElement.$.editThemeButton.click();
    const event = await eventPromise;
    assertTrue(!!event);
  });

  test('classic chrome button shows with background image', async () => {
    const theme = createTheme();
    theme.backgroundImage = createBackgroundImage('chrome://theme/foo');

    callbackRouterRemote.setTheme(theme);
    await callbackRouterRemote.$.flushForTesting();

    assertTrue(!getClassicChromeButton().hidden);
  });

  test('classic chrome button does not show with classic chrome', async () => {
    const theme = createTheme();

    callbackRouterRemote.setTheme(theme);
    await callbackRouterRemote.$.flushForTesting();

    assertTrue(getClassicChromeButton().hidden);
  });

  test('classic chrome button sets theme to classic chrome', async () => {
    const theme = createTheme();
    theme.backgroundImage = createBackgroundImage('chrome://theme/foo');

    callbackRouterRemote.setTheme(theme);
    await callbackRouterRemote.$.flushForTesting();

    getClassicChromeButton().click();
    assertEquals(1, handler.getCallCount('removeBackgroundImage'));
    assertEquals(1, handler.getCallCount('setDefaultColor'));
  });

  test('classic chrome button is a hover button', () => {
    assertEquals(
        'CUSTOMIZE-CHROME-HOVER-BUTTON', getClassicChromeButton().tagName);
  });

  test('announce default theme starting with non-default theme', async () => {
    loadTimeData.overrideValues({
      updatedToClassicChrome: 'Theme updated to Classic Chrome',
    });

    // Add listener to count announcements.
    let announcementCount = 0;
    const updateAnnouncementCount = () => {
      announcementCount += 1;
    };
    document.body.addEventListener(
        'cr-a11y-announcer-messages-sent', updateAnnouncementCount);
    const announcementPromise =
        eventToPromise<CrA11yAnnouncerMessagesSentEvent>(
            'cr-a11y-announcer-messages-sent', document.body);

    // Set non-classic chrome theme.
    let theme = createTheme();
    theme.backgroundImage = createBackgroundImage('chrome://theme/foo');

    callbackRouterRemote.setTheme(theme);
    await callbackRouterRemote.$.flushForTesting();

    // Set classic chrome. This should announce.
    theme = createTheme();

    callbackRouterRemote.setTheme(theme);
    await callbackRouterRemote.$.flushForTesting();

    const announcement = await announcementPromise;
    assertEquals(announcementCount, 1);
    assertTrue(!!announcement);
    assertTrue(announcement.detail.messages.includes(
        'Theme updated to Classic Chrome'));

    // Cleanup event listener.
    document.body.removeEventListener(
        'cr-a11y-announcer-messages-sent', updateAnnouncementCount);
  });

  test('announce default theme starting with default theme', async () => {
    loadTimeData.overrideValues({
      updatedToClassicChrome: 'Theme updated to Classic Chrome',
    });

    // Add listener to count announcements.
    let announcementCount = 0;
    const updateAnnouncementCount = () => {
      announcementCount += 1;
    };
    document.body.addEventListener(
        'cr-a11y-announcer-messages-sent', updateAnnouncementCount);
    const announcementPromise =
        eventToPromise<CrA11yAnnouncerMessagesSentEvent>(
            'cr-a11y-announcer-messages-sent', document.body);

    // Set initial classic chrome, which should not announce, since
    // it is the initial theme.
    let theme = createTheme();

    callbackRouterRemote.setTheme(theme);
    await callbackRouterRemote.$.flushForTesting();

    // Set non-classic chrome theme.
    theme = createTheme();
    theme.backgroundImage = createBackgroundImage('chrome://theme/foo');

    callbackRouterRemote.setTheme(theme);
    await callbackRouterRemote.$.flushForTesting();

    // Set classic chrome. This should announce.
    theme = createTheme();

    callbackRouterRemote.setTheme(theme);
    await callbackRouterRemote.$.flushForTesting();

    const announcement = await announcementPromise;
    assertEquals(announcementCount, 1);
    assertTrue(!!announcement);
    assertTrue(announcement.detail.messages.includes(
        'Theme updated to Classic Chrome'));

    // Cleanup event listener.
    document.body.removeEventListener(
        'cr-a11y-announcer-messages-sent', updateAnnouncementCount);
  });

  test(
      'move focus to edit theme when classic chrome button disappears',
      async () => {
        // Arrange.
        let theme = createTheme();
        theme.backgroundImage = createBackgroundImage('chrome://theme/foo');

        callbackRouterRemote.setTheme(theme);
        await callbackRouterRemote.$.flushForTesting();

        // Act.
        getClassicChromeButton().focus();
        assertEquals(
            appearanceElement.shadowRoot.activeElement,
            getClassicChromeButton());

        theme = createTheme();
        callbackRouterRemote.setTheme(theme);
        await callbackRouterRemote.$.flushForTesting();

        // Assert.
        assertEquals(
            appearanceElement.shadowRoot.activeElement,
            appearanceElement.$.editThemeButton);
      });

  test(
      'do not move focus if not on classic chrome button when set',
      async () => {
        // Arrange.
        let theme = createTheme();
        theme.backgroundImage = createBackgroundImage('chrome://theme/foo');

        callbackRouterRemote.setTheme(theme);
        await callbackRouterRemote.$.flushForTesting();
        const focusedElement = appearanceElement.shadowRoot.activeElement;
        assertNotEquals(focusedElement, getClassicChromeButton());

        // Act.
        theme = createTheme();

        callbackRouterRemote.setTheme(theme);
        await callbackRouterRemote.$.flushForTesting();

        // Assert.
        assertEquals(
            appearanceElement.shadowRoot.activeElement, focusedElement);
      });

  test('1P view shows when 3P theme info not set', async () => {
    const theme = createTheme();

    callbackRouterRemote.setTheme(theme);
    await callbackRouterRemote.$.flushForTesting();
    assertNotStyle(appearanceElement.$.themeSnapshot, 'display', 'none');
    assertNotStyle(appearanceElement.$.chromeColors, 'display', 'none');
    assertStyle(
        appearanceElement.$.thirdPartyThemeLinkButton, 'display', 'none');
  });

  test(
      'theme snapshot is tabbable and triggers edit theme on keydown',
      async () => {
        const theme = createTheme();
        callbackRouterRemote.setTheme(theme);
        await callbackRouterRemote.$.flushForTesting();

        const snapshot = appearanceElement.$.themeSnapshot;
        assertEquals('button', snapshot.getAttribute('role'));
        assertEquals('0', snapshot.getAttribute('tabindex'));

        // Test Enter key
        const enterPromise =
            eventToPromise('edit-theme-click', appearanceElement);
        snapshot.dispatchEvent(new KeyboardEvent('keydown', {key: 'Enter'}));
        const enterEvent = await enterPromise;
        assertTrue(!!enterEvent);

        // Test Space key
        const spacePromise =
            eventToPromise('edit-theme-click', appearanceElement);
        snapshot.dispatchEvent(new KeyboardEvent('keydown', {key: ' '}));
        const spaceEvent = await spacePromise;
        assertTrue(!!spaceEvent);
      });

  test('respects policy for edit theme', async () => {
    const theme = createTheme();
    theme.backgroundManagedByPolicy = true;
    callbackRouterRemote.setTheme(theme);
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    appearanceElement.$.editThemeButton.click();
    await microtasksFinished();

    const managedDialog =
        $$<ManagedDialogElement>(appearanceElement, 'managed-dialog');
    assertTrue(!!managedDialog);
    assertTrue(managedDialog.$.dialog.open);
  });

  test('respects policy for reset', async () => {
    const theme = createTheme();
    theme.backgroundManagedByPolicy = true;
    callbackRouterRemote.setTheme(theme);
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    getClassicChromeButton().click();
    await microtasksFinished();

    const managedDialog =
        $$<ManagedDialogElement>(appearanceElement, 'managed-dialog');
    assertTrue(!!managedDialog);
    assertTrue(managedDialog.$.dialog.open);
    assertEquals(0, handler.getCallCount('setDefaultColor'));
    assertEquals(0, handler.getCallCount('removeBackgroundImage'));
  });


  test('shows managed name and description', async () => {
    // Arrange.
    const theme = createTheme();
    theme.backgroundImage = createBackgroundImage('chrome://theme/foo');
    callbackRouterRemote.setTheme(theme);
    // Set any non-1P WebUI NTP type.
    callbackRouterRemote.attachedTabStateUpdated(
        NewTabPageType.kThirdPartyWebUI);
    await microtasksFinished();

    // Act.
    const name = 'foo';
    const desc = 'bar';
    callbackRouterRemote.ntpManagedByNameUpdated(name, desc);
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    const managedButton = $$<HoverButtonElement>(
        appearanceElement, '#thirdPartyManageLinkButton');
    assertTrue(!!managedButton);
    assertEquals(name, managedButton.label);
    assertEquals(desc, managedButton.labelDescription);
  });

  suite('DisableDeviceTheme', () => {
    suiteSetup(() => {
      loadTimeData.overrideValues({
        'showDeviceThemeToggle': false,
      });
    });

    test(
        'follow theme toggle is hidden when showDeviceThemeToggle is false',
        async () => {
          const theme = createTheme();

          callbackRouterRemote.setTheme(theme);
          await callbackRouterRemote.$.flushForTesting();

          assertTrue(appearanceElement.$.followThemeToggle.hidden);
        });
  });

  suite('ShowDeviceTheme', () => {
    suiteSetup(() => {
      loadTimeData.overrideValues({
        'showDeviceThemeToggle': true,
      });
    });

    test('follow theme toggle responds to theme value', async () => {
      const theme = createTheme();
      theme.followDeviceTheme = true;

      callbackRouterRemote.setTheme(theme);
      await callbackRouterRemote.$.flushForTesting();

      assertTrue(appearanceElement.$.followThemeToggleControl.checked);
    });

    test('follow theme toggle triggers setFollowDeviceTheme', async () => {
      const theme = createTheme();
      theme.followDeviceTheme = false;

      callbackRouterRemote.setTheme(theme);
      await callbackRouterRemote.$.flushForTesting();

      assertTrue(!appearanceElement.$.followThemeToggleControl.checked);

      const setFollowDeviceTheme = handler.whenCalled('setFollowDeviceTheme');
      appearanceElement.$.followThemeToggleControl.click();
      const followDevice = await setFollowDeviceTheme;

      // Clicking on the toggle should result in a request to stop following the
      // theme.
      assertEquals(1, handler.getCallCount('setFollowDeviceTheme'));
      assertTrue(followDevice);
    });

    test(
        'follow theme toggle is shown when showDeviceThemeToggle is true',
        async () => {
          const theme = createTheme();

          callbackRouterRemote.setTheme(theme);
          await callbackRouterRemote.$.flushForTesting();

          assertTrue(!appearanceElement.$.followThemeToggle.hidden);
        });

    test('follow theme toggle is hidden with third party theme', async () => {
      const theme = createTheme();
      theme.thirdPartyThemeInfo = createThirdPartyThemeInfo('foo', 'bar');

      callbackRouterRemote.setTheme(theme);
      await callbackRouterRemote.$.flushForTesting();

      assertTrue(appearanceElement.$.followThemeToggle.hidden);
    });
  });

  test('clicking follow theme title does not toggle by default', async () => {
    const title =
        $$<HTMLElement>(appearanceElement, '#followThemeToggleTitle')!;
    assertFalse(title.hasAttribute('aria-hidden'));

    title.click();
    await microtasksFinished();
    assertEquals(0, handler.getCallCount('setFollowDeviceTheme'));
  });

  suite('ThemeToggleRowsClickable', () => {
    suiteSetup(() => {
      loadTimeData.overrideValues({themeToggleRowsClickable: true});
    });

    suiteTeardown(() => {
      loadTimeData.overrideValues({themeToggleRowsClickable: false});
    });

    test('clicking anywhere in follow theme row toggles it', async () => {
      const title =
          $$<HTMLElement>(appearanceElement, '#followThemeToggleTitle')!;
      assertEquals('true', title.getAttribute('aria-hidden'));

      title.click();
      // cr-toggle ignores click() after a drag, so the row must not rely on it.
      await dragToggle(appearanceElement.$.followThemeToggleControl);
      title.click();
      appearanceElement.$.followThemeToggle.click();
      await microtasksFinished();
      assertDeepEquals(
          [true, false, true, false], handler.getArgs('setFollowDeviceTheme'));
      assertFalse(appearanceElement.$.followThemeToggleControl.checked);
    });
  });

  suite('showBottomDivider', () => {
    ([
      [true, true],
      [true, false],
      [false, true],
      [false, false],
    ] as boolean[][])
        .forEach(([showClassicChromeButton, showDeviceThemeToggle]) => {
          const showBottomDivider =
              showClassicChromeButton || showDeviceThemeToggle;
          const buttonString =
              `showClassicChromeButton ${showClassicChromeButton}`;
          const toggleString = `showDeviceThemeToggle ${showDeviceThemeToggle}`;

          test(
              `${showBottomDivider} when ${buttonString} and ${toggleString}`,
              async () => {
                loadTimeData.overrideValues({showDeviceThemeToggle});
                const theme = createTheme();
                if (showClassicChromeButton) {
                  theme.backgroundImage =
                      createBackgroundImage('chrome://theme/foo');
                }

                callbackRouterRemote.setTheme(theme);
                await callbackRouterRemote.$.flushForTesting();

                assertNotEquals(
                    getClassicChromeButton().hidden, showClassicChromeButton);
                assertNotEquals(
                    appearanceElement.$.followThemeToggle.hidden,
                    showDeviceThemeToggle);
                assertNotEquals(
                    (appearanceElement.shadowRoot.querySelectorAll(
                         '.sp-hr')[1]! as HTMLElement)
                        .hidden,
                    showBottomDivider);
              });
        });
  });

  suite('third party theme', () => {
    test('3P view shows when 3P theme info is set', async () => {
      const theme = createTheme();
      theme.thirdPartyThemeInfo = createThirdPartyThemeInfo('foo', 'bar');

      callbackRouterRemote.setTheme(theme);
      await callbackRouterRemote.$.flushForTesting();
      assertNotStyle(
          appearanceElement.$.thirdPartyThemeLinkButton, 'display', 'none');
      assertStyle(appearanceElement.$.themeSnapshot, 'display', 'none');
      assertStyle(appearanceElement.$.chromeColors, 'display', 'none');
      if (loadTimeData.getBoolean('footerEnabled')) {
        assertStyle(getClassicChromeButton(), 'display', 'none');
      } else {
        assertNotStyle(getClassicChromeButton(), 'display', 'none');
      }
    });

    test('clicking 3P theme link opens theme page', async () => {
      // Arrange.
      const theme = createTheme();
      theme.thirdPartyThemeInfo = createThirdPartyThemeInfo('foo', 'Foo Name');

      // Act.
      callbackRouterRemote.setTheme(theme);
      await callbackRouterRemote.$.flushForTesting();

      // Assert.
      appearanceElement.$.thirdPartyThemeLinkButton.click();
      assertEquals(1, handler.getCallCount('openThirdPartyThemePage'));
    });
  });

  test('uploaded image shows button and no snapshot', async () => {
    const theme = createTheme();
    theme.backgroundImage = createBackgroundImage('local');
    theme.backgroundImage.isUploadedImage = true;

    callbackRouterRemote.setTheme(theme);
    await callbackRouterRemote.$.flushForTesting();

    assertStyle(
        appearanceElement.$.thirdPartyThemeLinkButton, 'display', 'none');
    assertNotStyle(appearanceElement.$.uploadedImageButton, 'display', 'none');
    assertStyle(appearanceElement.$.searchedImageButton, 'display', 'none');
    assertNotStyle(getClassicChromeButton(), 'display', 'none');
    assertStyle(appearanceElement.$.themeSnapshot, 'display', 'none');
    assertNotStyle(appearanceElement.$.chromeColors, 'display', 'none');
  });

  test('uploadedImageButton opens upload image dialog', async () => {
    const theme = createTheme();
    theme.backgroundImage = createBackgroundImage('local');
    theme.backgroundImage.isUploadedImage = true;

    callbackRouterRemote.setTheme(theme);
    await callbackRouterRemote.$.flushForTesting();

    assertNotStyle(appearanceElement.$.uploadedImageButton, 'display', 'none');
    appearanceElement.$.uploadedImageButton.click();
    assertEquals(1, handler.getCallCount('chooseLocalCustomBackground'));
  });

  test('searched image shows button', async () => {
    const theme = createTheme();
    theme.backgroundImage = createBackgroundImage('searched');
    theme.backgroundImage.isUploadedImage = true;
    theme.backgroundImage.localBackgroundId = {
      low: BigInt(10),
      high: BigInt(20),
    };
    callbackRouterRemote.setTheme(theme);
    await callbackRouterRemote.$.flushForTesting();

    assertStyle(
        appearanceElement.$.thirdPartyThemeLinkButton, 'display', 'none');
    assertStyle(appearanceElement.$.uploadedImageButton, 'display', 'none');
    assertNotStyle(appearanceElement.$.searchedImageButton, 'display', 'none');
    assertNotStyle(getClassicChromeButton(), 'display', 'none');
    assertStyle(appearanceElement.$.themeSnapshot, 'display', 'none');
    assertNotStyle(appearanceElement.$.chromeColors, 'display', 'none');
  });

  test('searched image button opens themes when feature disabled', async () => {
    const clickEvent = eventToPromise('edit-theme-click', appearanceElement);
    appearanceElement.$.searchedImageButton.click();
    await clickEvent;
  });

  suite('WallpaperSearch', () => {
    suiteSetup(() => {
      loadTimeData.overrideValues({
        'wallpaperSearchEnabled': true,
      });
    });

    test(
        'searched image button opens wallpaper search when feature enabled',
        async () => {
          const clickEvent =
              eventToPromise('wallpaper-search-click', appearanceElement);
          appearanceElement.$.searchedImageButton.click();
          await clickEvent;
        });
  });

  suite('Metrics', () => {
    test('Clicking edit theme button sets metric', () => {
      appearanceElement.$.editThemeButton.click();

      assertEquals(
          1, metrics.count('NewTabPage.CustomizeChromeSidePanelAction'));
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.CustomizeChromeSidePanelAction',
              CustomizeChromeAction.EDIT_THEME_CLICKED));
    });

    test('Clicking set to classic Chrome button sets metric', async () => {
      const theme = createTheme();
      theme.backgroundImage = createBackgroundImage('chrome://theme/foo');

      callbackRouterRemote.setTheme(theme);
      await callbackRouterRemote.$.flushForTesting();

      getClassicChromeButton().click();

      assertEquals(
          1, metrics.count('NewTabPage.CustomizeChromeSidePanelAction'));
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.CustomizeChromeSidePanelAction',
              CustomizeChromeAction.SET_CLASSIC_CHROME_THEME_CLICKED));
    });
  });

  suite('WallpaperSearchButton', () => {
    suiteSetup(() => {
      loadTimeData.overrideValues({
        wallpaperSearchButtonEnabled: true,
        categoriesHeader: 'wallpaper search button enabled',
        changeTheme: 'wallpaper search button disabled',
      });
    });

    test('wallpaper search button shows if it is enabled', () => {
      // Both edit buttons show.
      assertTrue(!!appearanceElement.shadowRoot.querySelector(
          '#wallpaperSearchButton'));
      assertTrue(!!appearanceElement.$.editThemeButton);
      // Buttons share space in their parent container.
      const editThemeButtonWidth =
          appearanceElement.$.editThemeButton.offsetWidth;
      const wallpaperSearchButtonWidth =
          $$<HTMLElement>(
              appearanceElement, '#wallpaperSearchButton')!.offsetWidth;
      assertTrue(wallpaperSearchButtonWidth > 0 && editThemeButtonWidth > 0);
      const editButtonsContainerWidthMinusGap =
          $$<HTMLElement>(
              appearanceElement, '#editButtonsContainer')!.offsetWidth -
          8;
      assertEquals(
          editButtonsContainerWidthMinusGap,
          editThemeButtonWidth + wallpaperSearchButtonWidth);
      // Only wallpaper search button has an icon.
      assertNotStyle(
          $$(appearanceElement, '#wallpaperSearchButton .edit-theme-icon')!,
          'display', 'none');
      assertStyle(
          $$(appearanceElement, '#editThemeButton .edit-theme-icon')!,
          'display', 'none');
      // Edit theme button shows the right text.
      assertEquals(
          appearanceElement.$.editThemeButton.textContent.trim(),
          'wallpaper search button enabled');
    });

    test(
        'clicking wallpaper search button creates event and sets metric',
        async () => {
          const eventPromise =
              eventToPromise('wallpaper-search-click', appearanceElement);

          $$<HTMLElement>(appearanceElement, '#wallpaperSearchButton')!.click();

          const event = await eventPromise;
          assertTrue(!!event);
          assertEquals(
              1, metrics.count('NewTabPage.CustomizeChromeSidePanelAction'));
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.CustomizeChromeSidePanelAction',
                  CustomizeChromeAction
                      .WALLPAPER_SEARCH_APPEARANCE_BUTTON_CLICKED));
        });

    test('respects policy for wallpaper search button', async () => {
      const theme = createTheme();
      theme.backgroundManagedByPolicy = true;
      callbackRouterRemote.setTheme(theme);
      await callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();

      $$<HTMLElement>(appearanceElement, '#wallpaperSearchButton')!.click();
      await microtasksFinished();

      const managedDialog =
          $$<ManagedDialogElement>(appearanceElement, 'managed-dialog');
      assertTrue(!!managedDialog);
      assertTrue(managedDialog.$.dialog.open);
    });

    suite('ButtonDisabled', () => {
      suiteSetup(() => {
        loadTimeData.overrideValues({
          wallpaperSearchButtonEnabled: false,
        });
      });

      test('wallpaper search button is not shown if it is disabled', () => {
        // Only edit theme button shows.
        assertFalse(!!appearanceElement.shadowRoot.querySelector(
            '#wallpaperSearchButton'));
        assertTrue(!!appearanceElement.$.editThemeButton);
        // Edit theme button takes up the full container.
        assertEquals(
            $$<HTMLElement>(
                appearanceElement, '#editButtonsContainer')!.offsetWidth,
            appearanceElement.$.editThemeButton.offsetWidth);
        // Edit theme button shows an icon with the correct text.
        assertNotStyle(
            $$(appearanceElement, '#editThemeButton .edit-theme-icon')!,
            'display', 'none');
        assertEquals(
            $$<HTMLElement>(
                appearanceElement, '#editThemeButton')!.textContent.trim(),
            'wallpaper search button disabled');
      });
    });
  });

  suite('NtpFooterEnabled', () => {
    suiteSetup(() => {
      loadTimeData.overrideValues({
        footerEnabled: true,
      });
    });

    newTabPageTypes.forEach((t) => {
      test(`classic chrome button NTP type ${t}`, async () => {
        // Arrange.
        const theme = createTheme();
        theme.backgroundImage = createBackgroundImage('chrome://theme/foo');
        callbackRouterRemote.setTheme(theme);
        callbackRouterRemote.attachedTabStateUpdated(t);
        await microtasksFinished();

        // Assert.
        assertEquals(
            t === NewTabPageType.kFirstPartyWebUI ||
                t === NewTabPageType.kThirdPartyWebUI,
            !getClassicChromeButton().hidden);
      });
    });
  });

  test('source tab type should update the content', async () => {
    const idsControlledByIsSourceTabFirstPartyNtp = [
      '#editButtonsContainer',
      '#themeSnapshot',
    ];

    const idsNotControlledByIsSourceTabFirstPartyNtp = [
      '#thirdPartyThemeLinkButton',
      '#uploadedImageButton',
      '#searchedImageButton',
      '#chromeColors',
      '#followThemeToggle',
      '#followThemeToggleControl',
      '#editThemeButton',
      '#editThemeIcon',
    ];

    const checkIdsVisibility = (sourceTabType: NewTabPageType) => {
      idsControlledByIsSourceTabFirstPartyNtp.forEach(id => {
        assertEquals(
            sourceTabType === NewTabPageType.kFirstPartyWebUI,
            !!appearanceElement.shadowRoot.querySelector(id));
      });
      idsNotControlledByIsSourceTabFirstPartyNtp.forEach(
          id => assertTrue(!!appearanceElement.shadowRoot.querySelector(id)));
    };

    await newTabPageTypes.forEach(async t => {
      callbackRouterRemote.attachedTabStateUpdated(t);
      await microtasksFinished();
      checkIdsVisibility(t);
    });
  });

  suite('CustomizeChromeRefresh', () => {
    let originalChangeTheme: string;
    let originalWallpaperSearchButtonEnabled: boolean;

    suiteSetup(() => {
      originalChangeTheme = loadTimeData.getString('changeTheme');
      originalWallpaperSearchButtonEnabled =
          loadTimeData.getBoolean('wallpaperSearchButtonEnabled');
      // With wallpaper search off, the edit theme button shows the
      // changeTheme label and is the only button in its row.
      loadTimeData.overrideValues({
        changeTheme: 'A label that is long enough to wrap',
        customizeChromeRefresh: 'customize-chrome-refresh',
        wallpaperSearchButtonEnabled: false,
      });
      document.documentElement.setAttribute('customize-chrome-refresh', '');
    });

    suiteTeardown(() => {
      loadTimeData.overrideValues({
        changeTheme: originalChangeTheme,
        customizeChromeRefresh: '',
        wallpaperSearchButtonEnabled: originalWallpaperSearchButtonEnabled,
      });
      document.documentElement.removeAttribute('customize-chrome-refresh');
    });

    test('edit theme button is a GM3 tonal button', () => {
      // The refresh icon size has to win over the rounded icons one.
      document.documentElement.setAttribute('webui-rounded-icons', '');

      try {
        assertStyle(
            appearanceElement.$.editThemeButton, 'border-radius', '12px');
        const icon = $$(appearanceElement, '#editThemeIcon')!;
        assertStyle(icon, 'width', '20px');
        assertEquals(
            '20px',
            getComputedStyle(icon).getPropertyValue('--cr-icon-size').trim());
      } finally {
        document.documentElement.removeAttribute('webui-rounded-icons');
      }
    });

    test('edit theme button grows when its label wraps', () => {
      const button = appearanceElement.$.editThemeButton;
      const singleLineHeight = button.offsetHeight;
      assertEquals(40, singleLineHeight);
      // Narrow enough for the label to need more than one line.
      document.body.style.width = '150px';

      try {
        assertTrue(button.offsetHeight > singleLineHeight);
        assertTrue(button.scrollHeight <= button.clientHeight);
        assertTrue(button.scrollWidth <= button.clientWidth);
        assertTrue(
            button.offsetWidth <=
            $$<HTMLElement>(
                appearanceElement, '#editButtonsContainer')!.offsetWidth);
      } finally {
        document.body.style.width = '';
      }
    });


    async function setBackgroundImageTheme() {
      const theme = createTheme();
      theme.backgroundImage = createBackgroundImage('chrome://theme/foo');
      callbackRouterRemote.setTheme(theme);
      await callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
    }

    test('classic chrome button is a full width tonal button', async () => {
      await setBackgroundImageTheme();

      const button = getClassicChromeButton();
      assertEquals('CR-BUTTON', button.tagName);
      assertTrue(button.classList.contains('floating-button'));
      assertEquals(
          loadTimeData.getString('resetToClassicChrome'),
          button.textContent.trim());
      assertStyle(button, 'border-radius', '12px');
      const icon =
          button.querySelector<HTMLElement>('#setClassicChromeIcon')!;
      assertEquals('prefix-icon', icon.slot);
      assertTrue(window.getComputedStyle(icon)
                     .getPropertyValue('mask-image')
                     .includes('icons/autorenew.svg'));
      assertEquals(20, icon.offsetWidth);
      assertEquals(20, icon.offsetHeight);
      // Spans the card like the "Change theme" button.
      assertEquals(
          $$<HTMLElement>(
              appearanceElement, '#editButtonsContainer')!.offsetWidth,
          button.offsetWidth);
    });

    test('classic chrome button is hidden with classic chrome', async () => {
      callbackRouterRemote.setTheme(createTheme());
      await callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();

      assertStyle(getClassicChromeButton(), 'display', 'none');
    });

    test('classic chrome button grows when its label wraps', async () => {
      await setBackgroundImageTheme();
      // Narrow enough for the label to need more than one line.
      document.body.style.width = '150px';

      try {
        const button = getClassicChromeButton();
        assertTrue(button.offsetHeight > 40);
        assertTrue(button.scrollHeight <= button.clientHeight);
      } finally {
        document.body.style.width = '';
      }
    });

    test('classic chrome button sets theme to classic chrome', async () => {
      await setBackgroundImageTheme();

      getClassicChromeButton().click();

      assertEquals(1, handler.getCallCount('removeBackgroundImage'));
      assertEquals(1, handler.getCallCount('setDefaultColor'));
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.CustomizeChromeSidePanelAction',
              CustomizeChromeAction.SET_CLASSIC_CHROME_THEME_CLICKED));
    });

    test(
        'move focus to edit theme when classic chrome button disappears',
        async () => {
          await setBackgroundImageTheme();
          getClassicChromeButton().focus();
          // Compare ids: chai can't print two differing <cr-button>s.
          assertEquals(
              'setClassicChromeButton',
              appearanceElement.shadowRoot.activeElement?.id);

          callbackRouterRemote.setTheme(createTheme());
          await callbackRouterRemote.$.flushForTesting();

          assertEquals(
              'editThemeButton',
              appearanceElement.shadowRoot.activeElement?.id);
        });

    test('color swatches have a border and no tile', async () => {
      try {
        const swatch = await showDefaultColorSwatch();
        assertStyle(swatch, 'background-color', 'rgba(0, 0, 0, 0)');
        const svg = swatch.shadowRoot!.querySelector('svg')!;
        assertStyle(svg, 'border-top-style', 'solid');
        assertStyle(svg, 'border-top-color', 'rgb(1, 2, 3)');
        assertStyle(svg, 'background-color', 'rgba(0, 0, 0, 0)');
        // Unminified builds keep the line break of the declaration.
        const hook =
            getComputedStyle(svg)
                .getPropertyValue('--cr-theme-color-swatch-focus-outline')
                .trim()
                .replace(/\s+/g, ' ');
        assertEquals('2px solid rgb(10, 11, 12)', hook);
      } finally {
        removeSwatchColorTokens();
      }
    });

    test('custom color swatch has a fill and a border', async () => {
      try {
        await showDefaultColorSwatch();
        const svg = getCustomColorSwatch();
        assertStyle(svg, 'background-color', 'rgb(7, 8, 9)');
        assertStyle(svg, 'border-top-color', 'rgb(1, 2, 3)');
      } finally {
        removeSwatchColorTokens();
      }
    });

    test('bottom divider stays visible', async () => {
      await setBackgroundImageTheme();

      const dividers = appearanceElement.shadowRoot.querySelectorAll('.sp-hr');
      assertEquals(2, dividers.length);
      assertFalse((dividers[1] as HTMLElement).hidden);
      assertNotStyle(dividers[1] as HTMLElement, 'display', 'none');
    });
  });
});
