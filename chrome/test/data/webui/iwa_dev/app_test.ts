// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://iwa-dev/app.js';

import {ERROR_TOAST_DURATION_MS, getStoredUpdateOptions, getUpdateOptionsStorageKey, MIN_UPDATE_DELAY_MS, saveStoredUpdateOptions, TOAST_DURATION_MS} from 'chrome://iwa-dev/app.js';
import type {IwaDevAppElement} from 'chrome://iwa-dev/app.js';
import type {InstalledAppListItemElement} from 'chrome://iwa-dev/installed_app_list_item.js';
import type {IwaDevModeAppInfo, PageCallbackRouter, UpdateManifest, UpdateManifestOptions, UpdateResult} from 'chrome://iwa-dev/iwa_dev.mojom-webui.js';
import {browserProxyFactory, PageHandlerRemote} from 'chrome://iwa-dev/iwa_dev.mojom-webui.js';
import type {IwaDevUpdateOptionsDialogElement} from 'chrome://iwa-dev/update_options_dialog.js';
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import type {CrToggleElement} from 'chrome://resources/cr_elements/cr_toggle/cr_toggle.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {Code} from 'chrome://resources/mojo/mojo/public/mojom/base/error.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {MockTimer} from 'chrome://webui-test/mock_timer.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('<iwa-dev-app>', () => {
  let app: IwaDevAppElement;
  let handler: TestMock<PageHandlerRemote>&PageHandlerRemote;

  let installedListener: ((appInfo: IwaDevModeAppInfo) => void)|undefined =
      undefined;
  let updatedListener: ((appInfo: IwaDevModeAppInfo) => void)|undefined =
      undefined;
  let uninstalledListener: ((appId: string) => void)|undefined = undefined;
  let updateApplyFailedListener:
      ((appId: string, errorMessage: string) => void)|undefined = undefined;

  setup(() => {
    window.localStorage.clear();
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = TestMock.fromClass(PageHandlerRemote);
    browserProxyFactory.setInstance({
      handler: handler,
      callbackRouter: {
        onAppInstalled: {
          addListener: (listener: (appInfo: IwaDevModeAppInfo) => void) => {
            installedListener = listener;
            return 1;
          },
        },
        onAppUpdated: {
          addListener: (listener: (appInfo: IwaDevModeAppInfo) => void) => {
            updatedListener = listener;
            return 2;
          },
        },
        onAppUninstalled: {
          addListener: (listener: (appId: string) => void) => {
            uninstalledListener = listener;
            return 3;
          },
        },
        onUpdateApplyFailed: {
          addListener:
              (listener: (appId: string, errorMessage: string) => void) => {
                updateApplyFailedListener = listener;
                return 4;
              },
        },
        removeListener: () => {},
      } as unknown as PageCallbackRouter,
    });
  });

  teardown(() => {
    installedListener = undefined;
    updatedListener = undefined;
    uninstalledListener = undefined;
    updateApplyFailedListener = undefined;
  });

  function createApp(
      devModeEnabled: boolean = true,
      devToolsRestrictedByAdmin: boolean = false, iwaEnabled: boolean = true) {
    loadTimeData.overrideValues({
      isIwaEnabled: iwaEnabled,
      isIwaDevModeEnabled: devModeEnabled,
      isDevToolsRestrictedByAdmin: devToolsRestrictedByAdmin,
    });
    app = document.createElement('iwa-dev-app');
    document.body.appendChild(app);
  }

  function getToast() {
    const toast = app.shadowRoot.querySelector('cr-toast');
    assertTrue(!!toast);
    return toast;
  }

  function getToastMessage(): string {
    return app.shadowRoot.querySelector('#toast-message')
               ?.textContent?.trim() ??
        '';
  }

  function getToastActionButton(): HTMLElement|null {
    return app.shadowRoot.querySelector<HTMLElement>('#toast-action-btn');
  }

  function getToastCloseButton(): HTMLElement|null {
    return app.shadowRoot.querySelector<HTMLElement>('#toast-close-btn');
  }

  function getInstallDialog() {
    const dialog = app.shadowRoot.querySelector('iwa-dev-install-dialog');
    assertTrue(!!dialog);
    return dialog;
  }

  function getDevModeToggle(): CrToggleElement {
    const toggle =
        app.shadowRoot.querySelector<CrToggleElement>('#devModeToggle');
    assertTrue(!!toggle);
    return toggle;
  }

  function createBundleInstalledAppInfo(): IwaDevModeAppInfo {
    return {
      appId: 'test-bundle-app-id',
      webBundleId: 'test-bundle-id',
      name: 'Test Bundle App',
      installedVersion: '1.0.0',
      source: {
        bundlePath: {
          path: '/path/to/app.swbn',
        },
      } as unknown as IwaDevModeAppInfo['source'],
      subApps: [],
      pendingUpdateVersion: null,
    };
  }

  function createProxyInstalledAppInfo(): IwaDevModeAppInfo {
    return {
      appId: 'test-app-id',
      webBundleId: 'test-bundle-id',
      name: 'Test App',
      installedVersion: '1.0.0',
      source: {
        proxyOrigin: {
          scheme: 'https',
          host: 'example.com',
          port: 443,
          nonceIfOpaque: null,
        },
      },
      subApps: [],
      pendingUpdateVersion: null,
    };
  }

  function createManifestInstalledAppInfo(): IwaDevModeAppInfo {
    return {
      appId: 'test-manifest-app-id',
      webBundleId: 'test-bundle-id',
      name: 'Test Manifest App',
      installedVersion: '1.0.0',
      source: {
        updateInfo: {
          updateManifestUrl: 'https://example.com/manifest.json',
          updateChannel: 'default',
        },
      } as unknown as IwaDevModeAppInfo['source'],
      subApps: [],
      pendingUpdateVersion: null,
    };
  }

  async function setupManifestInstalledApp(options?: UpdateManifestOptions):
      Promise<IwaDevModeAppInfo> {
    const appInfo = createManifestInstalledAppInfo();
    if (options) {
      saveStoredUpdateOptions(appInfo.appId, options);
    }
    handler.setResultFor(
        'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
    createApp(/*devModeEnabled=*/ true);
    await handler.whenCalled('getInstalledAppsInfo');
    await microtasksFinished();
    return appInfo;
  }

  function getListItems(): NodeListOf<InstalledAppListItemElement> {
    return app.shadowRoot.querySelectorAll<InstalledAppListItemElement>(
        'installed-app-list-item');
  }

  function getAppIconElement(itemIndex: number = 0): HTMLElement {
    const items = getListItems();
    assertTrue(items.length > itemIndex);
    const appIcon = items[itemIndex]!.shadowRoot.querySelector<HTMLElement>(
        '#main-row .icon-circle');
    assertTrue(!!appIcon);
    return appIcon;
  }

  function clickAppIcon(itemIndex: number = 0) {
    getAppIconElement(itemIndex).click();
  }

  function getAppNameElement(itemIndex: number = 0): HTMLElement {
    const items = getListItems();
    assertTrue(items.length > itemIndex);
    const appName = items[itemIndex]!.shadowRoot.querySelector<HTMLElement>(
        '#main-row .app-name');
    assertTrue(!!appName);
    return appName;
  }

  function clickAppName(itemIndex: number = 0) {
    getAppNameElement(itemIndex).click();
  }

  function getUpdateButton(itemIndex: number = 0): HTMLButtonElement {
    const items = getListItems();
    assertTrue(items.length > itemIndex);
    const updateButton =
        items[itemIndex]!.shadowRoot.querySelector<HTMLButtonElement>(
            '#update-btn');
    assertTrue(!!updateButton);
    return updateButton;
  }

  function clickUpdateButton(itemIndex: number = 0) {
    getUpdateButton(itemIndex).click();
  }

  function getUpdateOptionsButton(itemIndex: number = 0): CrButtonElement {
    const items = getListItems();
    assertTrue(items.length > itemIndex);
    const optionsButton =
        items[itemIndex]!.shadowRoot.querySelector<CrButtonElement>(
            '#update-options-btn');
    assertTrue(!!optionsButton);
    return optionsButton;
  }

  function getPendingUpdateNotice(itemIndex: number = 0): HTMLElement|null {
    const items = getListItems();
    assertTrue(items.length > itemIndex);
    return items[itemIndex]!.shadowRoot.querySelector<HTMLElement>(
        '#pending-update-notice');
  }

  function getPendingUpdateNoticeMessage(itemIndex: number = 0): string {
    return getPendingUpdateNotice(itemIndex)
               ?.querySelector('.pending-update-message')
               ?.textContent?.replace(/\s+/g, ' ')
               .trim() ??
        '';
  }

  function getApplyPendingUpdateButton(itemIndex: number = 0): CrButtonElement|
      null {
    const items = getListItems();
    assertTrue(items.length > itemIndex);
    return items[itemIndex]!.shadowRoot.querySelector<CrButtonElement>(
        '#apply-pending-update-btn');
  }

  async function waitForUpdateCompletion() {
    await new Promise(resolve => setTimeout(resolve, MIN_UPDATE_DELAY_MS + 10));
    await microtasksFinished();
  }

  test(
      'display error message when IWA dev mode is disabled by policy',
      async () => {
        createApp(
            /*devModeEnabled=*/ false, /*devToolsRestrictedByAdmin=*/ true);
        await microtasksFinished();

        const message =
            app.shadowRoot.querySelector('#feature-disabled-message');
        assertTrue(!!message);
        assertTrue(message.textContent.includes(
            'Isolated Web App Developer Mode is disabled by your administrator.'));

        const toggle =
            app.shadowRoot.querySelector<CrToggleElement>('#devModeToggle');
        assertFalse(!!toggle);
      });

  test(
      'toggling dev mode calls setIwaDevModeEnabled and updates banner',
      async () => {
        handler.setResultFor('setIwaDevModeEnabled', Promise.resolve());
        createApp(/*devModeEnabled=*/ false);
        await microtasksFinished();

        const toggle = getDevModeToggle();
        assertFalse(toggle.checked);
        assertFalse(toggle.disabled);
        const relaunchBanner = app.shadowRoot.querySelector('#relaunch-banner');
        assertTrue(!!relaunchBanner);
        assertFalse(relaunchBanner.hasAttribute('show'));
        assertTrue(!!app.shadowRoot.querySelector('#feature-disabled-message'));

        toggle.click();
        assertTrue(await handler.whenCalled('setIwaDevModeEnabled'));
        await microtasksFinished();
        assertTrue(toggle.checked);
        assertTrue(relaunchBanner.hasAttribute('show'));
        assertFalse(!!app.shadowRoot.querySelector('#content'));
        const relaunchMessage =
            app.shadowRoot.querySelector('#feature-disabled-message');
        assertTrue(!!relaunchMessage);
        assertEquals(
            'Relaunch Chrome to finish enabling Developer mode.',
            relaunchMessage.textContent.trim());

        handler.resetResolver('setIwaDevModeEnabled');
        toggle.click();
        assertFalse(await handler.whenCalled('setIwaDevModeEnabled'));
        await microtasksFinished();
        assertFalse(toggle.checked);
        assertFalse(relaunchBanner.hasAttribute('show'));
        const disabledMessage =
            app.shadowRoot.querySelector('#feature-disabled-message');
        assertTrue(!!disabledMessage);
        assertTrue(disabledMessage.textContent.includes(
            'Turn on Developer mode to install and manage Isolated Web Apps.'));

        handler.resetResolver('setIwaDevModeEnabled');
        toggle.click();
        assertTrue(await handler.whenCalled('setIwaDevModeEnabled'));
        await microtasksFinished();

        const relaunchButton =
            app.shadowRoot.querySelector<HTMLElement>('#relaunchButton');
        assertTrue(!!relaunchButton);
        relaunchButton.click();
        await handler.whenCalled('restartBrowser');
      });

  test('display error message when IWAs are disabled', async () => {
    createApp(
        /*devModeEnabled=*/ false, /*devToolsRestrictedByAdmin=*/ false,
        /*iwaEnabled=*/ false);
    await microtasksFinished();

    const heading = app.shadowRoot.querySelector('h1');
    assertTrue(!!heading);
    assertEquals('Isolated Web App Developer Tool', heading.textContent.trim());

    const toggle = getDevModeToggle();
    assertFalse(toggle.checked);
    assertTrue(toggle.disabled);

    const toggleContainer =
        app.shadowRoot.querySelector<HTMLElement>('#dev-mode-toggle-container');
    assertTrue(!!toggleContainer);
    assertEquals('Enable Isolated Web Apps flag first.', toggleContainer.title);

    const message = app.shadowRoot.querySelector('#feature-disabled-message');
    assertTrue(!!message);
    assertTrue(
        message.textContent.includes('To use this page, please enable the'));
    const links = message.querySelectorAll('a');
    assertEquals(1, links.length);
    assertEquals('Isolated Web Apps', links[0]!.textContent.trim());
    assertEquals('chrome://flags/#enable-isolated-web-apps', links[0]!.href);
  });

  test('display message when IWA dev mode is disabled', async () => {
    createApp(/*devModeEnabled=*/ false);
    await microtasksFinished();

    const heading = app.shadowRoot.querySelector('h1');
    assertTrue(!!heading);
    assertEquals('Isolated Web App Developer Tool', heading.textContent.trim());

    const toggleContainer =
        app.shadowRoot.querySelector<HTMLElement>('#dev-mode-toggle-container');
    assertTrue(!!toggleContainer);
    assertEquals('', toggleContainer.title);

    const message = app.shadowRoot.querySelector('#feature-disabled-message');
    assertTrue(!!message);
    assertTrue(message.textContent.includes(
        'Turn on Developer mode to install and manage Isolated Web Apps.'));
  });

  test('display content when IWA dev mode is enabled', async () => {
    handler.setResultFor('getInstalledAppsInfo', Promise.resolve({apps: []}));
    createApp(/*devModeEnabled=*/ true);

    await handler.whenCalled('getInstalledAppsInfo');
    await microtasksFinished();

    const heading = app.shadowRoot.querySelector('h1');
    assertTrue(!!heading);
    assertEquals('Isolated Web App Developer Tool', heading.textContent.trim());

    const subtitle = app.shadowRoot.querySelector('#installed-apps-subtitle');
    assertTrue(!!subtitle);
    assertEquals(
        'Only apps installed via developer mode appear here.',
        subtitle.textContent.trim());

    assertFalse(!!app.shadowRoot.querySelector('#feature-disabled-message'));
  });

  test('display message when no IWAs installed', async () => {
    handler.setResultFor('getInstalledAppsInfo', Promise.resolve({apps: []}));
    createApp(/*devModeEnabled=*/ true);

    await handler.whenCalled('getInstalledAppsInfo');
    await microtasksFinished();

    const message = app.shadowRoot.querySelector('#iwa-list-message');
    assertTrue(!!message);
    assertTrue(message.textContent.includes(
        'No Isolated Web Apps installed in developer mode.'));
  });

  test('display list of installed apps', async () => {
    const apps: IwaDevModeAppInfo[] = [
      {
        appId: 'test-app-id',
        webBundleId: 'test-bundle-id',
        name: 'Test App',
        installedVersion: '1.0.0',
        source: {
          proxyOrigin: {
            scheme: 'https',
            host: 'example.com',
            port: 443,
            nonceIfOpaque: null,
          },
        },
        subApps: [],
        pendingUpdateVersion: null,
      },
    ];

    handler.setResultFor('getInstalledAppsInfo', Promise.resolve({apps}));
    createApp(/*devModeEnabled=*/ true);

    await handler.whenCalled('getInstalledAppsInfo');
    await microtasksFinished();

    const items = getListItems();
    assertEquals(1, items.length);
  });

  test('updates list when app is installed', async () => {
    handler.setResultFor('getInstalledAppsInfo', Promise.resolve({apps: []}));
    createApp(/*devModeEnabled=*/ true);

    await handler.whenCalled('getInstalledAppsInfo');
    await microtasksFinished();

    let items = getListItems();
    assertEquals(0, items.length);

    assertTrue(installedListener !== undefined);
    const appInfo = createProxyInstalledAppInfo();
    installedListener(appInfo);

    await microtasksFinished();

    items = getListItems();
    assertEquals(1, items.length);
    assertEquals(appInfo, items[0]!.app);
  });

  test('updates list when app is updated', async () => {
    const appInfo = createProxyInstalledAppInfo();
    handler.setResultFor(
        'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
    createApp(/*devModeEnabled=*/ true);

    await handler.whenCalled('getInstalledAppsInfo');
    await microtasksFinished();

    let items = getListItems();
    assertEquals(1, items.length);
    assertEquals(appInfo, items[0]!.app);

    assertTrue(updatedListener !== undefined);

    const updatedAppInfo = {...appInfo, installedVersion: '2.0.0'};
    updatedListener(updatedAppInfo);

    await microtasksFinished();

    items = getListItems();
    assertEquals(1, items.length);
    assertEquals(updatedAppInfo, items[0]!.app);
  });

  test('updates list when app is uninstalled', async () => {
    handler.setResultFor(
        'getInstalledAppsInfo',
        Promise.resolve({apps: [createProxyInstalledAppInfo()]}));
    createApp(/*devModeEnabled=*/ true);

    await handler.whenCalled('getInstalledAppsInfo');
    await microtasksFinished();

    let items = getListItems();
    assertEquals(1, items.length);

    assertTrue(uninstalledListener !== undefined);
    uninstalledListener('test-app-id');

    await microtasksFinished();

    items = getListItems();
    assertEquals(0, items.length);
  });

  test('calls uninstallApp when uninstall button is clicked', async () => {
    const appInfo = createProxyInstalledAppInfo();
    handler.setResultFor(
        'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
    createApp(/*devModeEnabled=*/ true);

    await handler.whenCalled('getInstalledAppsInfo');
    await microtasksFinished();

    const items = getListItems();
    assertEquals(1, items.length);

    const uninstallButton =
        items[0]!.shadowRoot.querySelector<HTMLElement>('#uninstall-btn');
    assertTrue(!!uninstallButton);
    uninstallButton.click();

    const appId = await handler.whenCalled('uninstallApp');
    assertEquals('test-app-id', appId);
  });

  test(
      'calls selectAndUpdateAppFromLocalWebBundle on update click for ' +
          'local bundle app (success)',
      async () => {
        const appInfo = createBundleInstalledAppInfo();
        handler.setResultFor(
            'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
        handler.setResultFor(
            'selectAndUpdateAppFromLocalWebBundle',
            Promise.resolve({updatedVersion: '2.0.0'}));
        createApp(/*devModeEnabled=*/ true);

        await handler.whenCalled('getInstalledAppsInfo');
        await microtasksFinished();

        assertEquals(1, getListItems().length);

        clickUpdateButton();

        const appId =
            await handler.whenCalled('selectAndUpdateAppFromLocalWebBundle');
        assertEquals('test-bundle-app-id', appId);

        await waitForUpdateCompletion();
        assertTrue(getToast().open);
        assertEquals(TOAST_DURATION_MS, getToast().duration);
        assertEquals(
            'Updated Test Bundle App to v2.0.0.',
            getToast().textContent?.trim());
      });

  test(
      'silently ignores cancelled local bundle update without delay',
      async () => {
        const appInfo = createBundleInstalledAppInfo();
        handler.setResultFor(
            'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
        handler.setResultFor(
            'selectAndUpdateAppFromLocalWebBundle',
            Promise.reject(
                {code: Code.kCancelled, message: 'No file selected'}));
        createApp(/*devModeEnabled=*/ true);

        await handler.whenCalled('getInstalledAppsInfo');
        await microtasksFinished();

        assertEquals(1, getListItems().length);

        clickUpdateButton();

        await handler.whenCalled('selectAndUpdateAppFromLocalWebBundle');
        await microtasksFinished();

        assertFalse(
            getUpdateButton().disabled,
            'Button should re-enable immediately without MIN_UPDATE_DELAY_MS');
        assertFalse(getToast().open);
      });

  test(
      'calls selectAndUpdateAppFromLocalWebBundle on update click for ' +
          'local bundle app (error)',
      async () => {
        const appInfo = createBundleInstalledAppInfo();
        handler.setResultFor(
            'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
        handler.setResultFor(
            'selectAndUpdateAppFromLocalWebBundle',
            Promise.reject(
                {code: Code.kInvalidArgument, message: 'Invalid bundle'}));
        createApp(/*devModeEnabled=*/ true);

        await handler.whenCalled('getInstalledAppsInfo');
        await microtasksFinished();

        assertEquals(1, getListItems().length);

        clickUpdateButton();

        await handler.whenCalled('selectAndUpdateAppFromLocalWebBundle');
        await waitForUpdateCompletion();

        assertTrue(getToast().open);
        assertEquals(ERROR_TOAST_DURATION_MS, getToast().duration);
        assertEquals(
            'Update failed for Test Bundle App: Invalid bundle',
            getToast().textContent?.trim());
      });

  test(
      'calls updateDevProxyInstalledApp on update click for ' +
          'proxy app (success)',
      async () => {
        const appInfo = createProxyInstalledAppInfo();
        handler.setResultFor(
            'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
        handler.setResultFor(
            'updateDevProxyInstalledApp',
            Promise.resolve({updatedVersion: '2.0.0'}));
        createApp(/*devModeEnabled=*/ true);

        await handler.whenCalled('getInstalledAppsInfo');
        await microtasksFinished();

        assertEquals(1, getListItems().length);

        clickUpdateButton();

        const appId = await handler.whenCalled('updateDevProxyInstalledApp');
        assertEquals('test-app-id', appId);

        await waitForUpdateCompletion();
        assertTrue(getToast().open);
        assertEquals(TOAST_DURATION_MS, getToast().duration);
        assertEquals(
            'Updated Test App to v2.0.0.', getToast().textContent?.trim());
      });

  test(
      'calls updateDevProxyInstalledApp on update click for ' +
          'proxy app (error)',
      async () => {
        const appInfo = createProxyInstalledAppInfo();
        handler.setResultFor(
            'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
        handler.setResultFor(
            'updateDevProxyInstalledApp',
            Promise.reject(
                {code: Code.kInvalidArgument, message: 'Network error'}));
        createApp(/*devModeEnabled=*/ true);

        await handler.whenCalled('getInstalledAppsInfo');
        await microtasksFinished();

        assertEquals(1, getListItems().length);

        clickUpdateButton();

        await handler.whenCalled('updateDevProxyInstalledApp');
        await waitForUpdateCompletion();

        assertTrue(getToast().open);
        assertEquals(ERROR_TOAST_DURATION_MS, getToast().duration);
        assertEquals(
            'Update failed for Test App: Network error',
            getToast().textContent?.trim());
      });

  test(
      'calls updateManifestInstalledApp on update click for ' +
          'manifest app (success)',
      async () => {
        handler.setResultFor(
            'updateManifestInstalledApp',
            Promise.resolve({updatedVersion: '2.0.0'}));
        await setupManifestInstalledApp();

        assertEquals(1, getListItems().length);

        clickUpdateButton();

        const [appId, options] =
            await handler.whenCalled('updateManifestInstalledApp');
        assertEquals('test-manifest-app-id', appId);
        assertDeepEquals(
            {allowDowngrades: false, pinnedVersion: null}, options);

        await waitForUpdateCompletion();
        assertTrue(getToast().open);
        assertEquals(TOAST_DURATION_MS, getToast().duration);
        assertEquals(
            'Updated Test Manifest App to v2.0.0.',
            getToast().textContent?.trim());
      });

  test('shows neutral toast when manifest update finds no update', async () => {
    handler.setResultFor(
        'updateManifestInstalledApp', Promise.resolve({noUpdateFound: {}}));
    await setupManifestInstalledApp();

    clickUpdateButton();

    await handler.whenCalled('updateManifestInstalledApp');
    await waitForUpdateCompletion();

    assertTrue(getToast().open);
    assertEquals(TOAST_DURATION_MS, getToast().duration);
    assertEquals('App is already up to date.', getToast().textContent?.trim());
  });

  test(
      'calls updateManifestInstalledApp on update click for ' +
          'manifest app (error)',
      async () => {
        handler.setResultFor('updateManifestInstalledApp', Promise.reject({
          code: Code.kInvalidArgument,
          message: 'Manifest download failed.',
        }));
        await setupManifestInstalledApp();

        assertEquals(1, getListItems().length);

        clickUpdateButton();

        await handler.whenCalled('updateManifestInstalledApp');
        await waitForUpdateCompletion();

        assertTrue(getToast().open);
        assertEquals(ERROR_TOAST_DURATION_MS, getToast().duration);
        assertEquals(
            'Update failed for Test Manifest App: Manifest download failed.',
            getToast().textContent?.trim());
      });

  test('error toast can be dismissed via close button', async () => {
    const appInfo = createProxyInstalledAppInfo();
    handler.setResultFor(
        'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
    handler.setResultFor(
        'updateDevProxyInstalledApp',
        Promise.reject(
            {code: Code.kInvalidArgument, message: 'Proxy unreachable'}));
    createApp(/*devModeEnabled=*/ true);

    await handler.whenCalled('getInstalledAppsInfo');
    await microtasksFinished();

    clickUpdateButton();
    await handler.whenCalled('updateDevProxyInstalledApp');
    await waitForUpdateCompletion();

    assertTrue(getToast().open);
    assertEquals(ERROR_TOAST_DURATION_MS, getToast().duration);
    const closeBtn = getToastCloseButton();
    assertTrue(!!closeBtn);
    assertEquals('cr:close', closeBtn.getAttribute('iron-icon'));
    assertEquals('Close', closeBtn.getAttribute('aria-label'));

    closeBtn.click();
    await microtasksFinished();
    assertFalse(getToast().open);
  });

  test(
      'success toast after error toast resets duration and can be dismissed',
      async () => {
        const appInfo = createProxyInstalledAppInfo();
        handler.setResultFor(
            'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
        handler.setResultFor(
            'updateDevProxyInstalledApp',
            Promise.reject(
                {code: Code.kInvalidArgument, message: 'Temporary error'}));
        createApp(/*devModeEnabled=*/ true);

        await handler.whenCalled('getInstalledAppsInfo');
        await microtasksFinished();

        clickUpdateButton();
        await handler.whenCalled('updateDevProxyInstalledApp');
        await waitForUpdateCompletion();

        assertTrue(getToast().open);
        assertEquals(ERROR_TOAST_DURATION_MS, getToast().duration);
        assertTrue(!!getToastCloseButton());

        handler.resetResolver('updateDevProxyInstalledApp');
        handler.setResultFor(
            'updateDevProxyInstalledApp',
            Promise.resolve({updatedVersion: '2.0.0'}));
        clickUpdateButton();
        await handler.whenCalled('updateDevProxyInstalledApp');
        await waitForUpdateCompletion();

        assertTrue(getToast().open);
        assertEquals(TOAST_DURATION_MS, getToast().duration);
        assertEquals(
            'Updated Test App to v2.0.0.', getToast().textContent?.trim());
        const closeBtn = getToastCloseButton();
        assertTrue(!!closeBtn);
        closeBtn.click();
        await microtasksFinished();
        assertFalse(getToast().open);
      });

  test(
      'focusing toast message pauses auto-hide without adding a tab stop',
      async () => {
        await setupManifestInstalledApp();
        handler.setResultFor('launchApp', Promise.resolve({success: false}));

        const mockTimer = new MockTimer();
        mockTimer.install();
        try {
          clickAppIcon();
          await handler.whenCalled('launchApp');
          await app.updateComplete;
          const toast = getToast();
          await toast.updateComplete;

          const toastMessage =
              app.shadowRoot.querySelector<HTMLElement>('#toast-message');
          assertTrue(!!toastMessage);
          assertEquals(-1, toastMessage.tabIndex);
          assertTrue(toast.open);

          let focusinFired = false;
          toast.addEventListener('focusin', () => {
            focusinFired = true;
          });

          toastMessage.focus();
          assertEquals(toastMessage, app.shadowRoot.activeElement);
          if (!focusinFired) {
            // Parallel browser_tests shards may run without OS window focus, so
            // focus() updates activeElement without firing focusin.
            toastMessage.dispatchEvent(
                new FocusEvent('focusin', {bubbles: true, composed: true}));
          }
          assertTrue(focusinFired);
          mockTimer.tick(ERROR_TOAST_DURATION_MS);
          await toast.updateComplete;
          assertTrue(toast.open);

          let focusoutFired = false;
          toast.addEventListener('focusout', () => {
            focusoutFired = true;
          });
          toastMessage.blur();
          if (!focusoutFired) {
            toastMessage.dispatchEvent(
                new FocusEvent('focusout', {bubbles: true, composed: true}));
          }
          mockTimer.tick(ERROR_TOAST_DURATION_MS);
          await toast.updateComplete;
          assertFalse(toast.open);
        } finally {
          mockTimer.uninstall();
        }
      });

  test('disables update button while update is in progress', async () => {
    let resolveUpdate!: (result: UpdateResult) => void;
    const updatePromise = new Promise<UpdateResult>(resolve => {
      resolveUpdate = resolve;
    });
    handler.setResultFor('updateManifestInstalledApp', updatePromise);
    await setupManifestInstalledApp();

    assertFalse(
        getUpdateButton().disabled, 'Button should be enabled initially');

    clickUpdateButton();
    await microtasksFinished();

    assertTrue(
        getUpdateButton().disabled, 'Button should be disabled after click');

    resolveUpdate({updatedVersion: '2.0.0'});
    await waitForUpdateCompletion();

    assertFalse(
        getUpdateButton().disabled,
        'Button should be enabled after update completes');
  });

  test('opens install dialog on install button click', async () => {
    handler.setResultFor('getInstalledAppsInfo', Promise.resolve({apps: []}));

    createApp(/*devModeEnabled=*/ true);
    await handler.whenCalled('getInstalledAppsInfo');
    await microtasksFinished();

    const dialog = getInstallDialog();

    const crDialog = dialog.$.dialog;
    assertTrue(!!crDialog);
    assertFalse(crDialog.open);

    const installButton =
        app.shadowRoot.querySelector<HTMLElement>('#installButton');
    assertTrue(!!installButton);
    installButton.click();
    await microtasksFinished();

    assertTrue(crDialog.open);
  });

  test(
      'calls installAppFromDevProxy when dialog requests ' +
          'install from dev proxy',
      async () => {
        handler.setResultFor(
            'getInstalledAppsInfo', Promise.resolve({apps: []}));
        handler.setResultFor('installAppFromDevProxy', Promise.resolve());

        createApp(/*devModeEnabled=*/ true);
        await handler.whenCalled('getInstalledAppsInfo');
        await microtasksFinished();

        const dialog = getInstallDialog();

        const devProxyUrl = 'http://localhost:8080';
        dialog.dispatchEvent(new CustomEvent('request-install-from-dev-proxy', {
          detail: {url: devProxyUrl},
        }));
        const url = await handler.whenCalled('installAppFromDevProxy');
        assertEquals(devProxyUrl, url);

        await microtasksFinished();
        assertTrue(getToast().open);
        assertEquals(
            'Installation successful!', getToast().textContent?.trim());
      });

  test(
      'calls installStagedLocalWebBundle when dialog requests ' +
          'install from local bundle',
      async () => {
        handler.setResultFor(
            'getInstalledAppsInfo', Promise.resolve({apps: []}));
        handler.setResultFor('installStagedLocalWebBundle', Promise.resolve());

        createApp(/*devModeEnabled=*/ true);
        await handler.whenCalled('getInstalledAppsInfo');
        await microtasksFinished();

        const dialog = getInstallDialog();

        dialog.dispatchEvent(
            new CustomEvent('request-install-from-local-bundle'));
        await handler.whenCalled('installStagedLocalWebBundle');
        await microtasksFinished();

        const crDialog = dialog.$.dialog;
        assertTrue(!!crDialog);
        assertFalse(crDialog.open);
        assertTrue(getToast().open);
        assertEquals(
            'Installation successful!', getToast().textContent?.trim());
      });

  test('displays error when local bundle installation fails', async () => {
    handler.setResultFor('getInstalledAppsInfo', Promise.resolve({apps: []}));
    const errorMessage = 'Installation failed';
    handler.setResultFor(
        'installStagedLocalWebBundle', Promise.reject({message: errorMessage}));

    createApp(/*devModeEnabled=*/ true);
    await handler.whenCalled('getInstalledAppsInfo');
    await microtasksFinished();

    const dialog = getInstallDialog();

    dialog.dispatchEvent(new CustomEvent('request-install-from-local-bundle'));
    await handler.whenCalled('installStagedLocalWebBundle');
    await microtasksFinished();

    const errorDiv =
        dialog.shadowRoot.querySelector<HTMLElement>('.error-message');
    assertTrue(!!errorDiv);
    assertEquals(errorMessage, errorDiv.textContent?.trim());
  });

  async function testParseUpdateManifestFromUrl(
      mojoResult: Promise<UpdateManifest>):
      Promise<{success?: UpdateManifest, error?: string}> {
    handler.setResultFor('getInstalledAppsInfo', Promise.resolve({apps: []}));
    handler.setResultFor('parseUpdateManifestFromUrl', mojoResult);

    createApp(/*devModeEnabled=*/ true);
    await handler.whenCalled('getInstalledAppsInfo');
    await microtasksFinished();

    const testUrl = 'https://example.com/manifest.json';
    let callbackResult: {success?: UpdateManifest, error?: string}|undefined;

    getInstallDialog().dispatchEvent(
        new CustomEvent('request-parse-update-manifest-from-url', {
          detail: {
            url: testUrl,
            callback: (result: {success?: UpdateManifest, error?: string}) => {
              callbackResult = result;
            },
          },
        }));

    const urlArg = await handler.whenCalled('parseUpdateManifestFromUrl');
    assertEquals(testUrl, urlArg);

    await microtasksFinished();
    assertTrue(callbackResult !== undefined);
    return callbackResult;
  }

  test(
      'calls parseUpdateManifestFromUrl when dialog requests ' +
          'parse update manifest from url (success)',
      async () => {
        const mockManifest: UpdateManifest = {
          versions: [{
            version: '1.0.0',
            src: 'https://example.com/bundle.swbn',
            channels: ['stable'],
          }],
          channels: [{channel: 'stable', displayName: 'Stable'}],
        };
        const result =
            await testParseUpdateManifestFromUrl(Promise.resolve(mockManifest));
        assertEquals(mockManifest, result.success);
      });

  test(
      'calls parseUpdateManifestFromUrl when dialog requests ' +
          'parse update manifest from url (error)',
      async () => {
        const errorMessage = 'Manifest fetch failed: 404 Not Found';
        const result =
            await testParseUpdateManifestFromUrl(Promise.reject(errorMessage));
        assertEquals(errorMessage, result.error);
      });

  test(
      'calls installAppFromUpdateManifest when dialog requests ' +
          'install from update manifest',
      async () => {
        handler.setResultFor(
            'getInstalledAppsInfo', Promise.resolve({apps: []}));
        handler.setResultFor('installAppFromUpdateManifest', Promise.resolve());

        createApp(/*devModeEnabled=*/ true);
        await handler.whenCalled('getInstalledAppsInfo');
        await microtasksFinished();

        const webBundleUrl = 'http://localhost:8080/app.swbn';
        const updateInfo = {
          updateManifestUrl: 'http://localhost:8080/manifest.json',
          updateChannel: 'stable',
        };
        getInstallDialog().dispatchEvent(
            new CustomEvent('request-install-from-update-manifest', {
              detail: {webBundleUrl, updateInfo},
            }));
        const [bundleUrlArg, updateInfoArg] =
            await handler.whenCalled('installAppFromUpdateManifest');
        assertEquals(webBundleUrl, bundleUrlArg);
        assertDeepEquals(updateInfo, updateInfoArg);

        await microtasksFinished();
        assertTrue(getToast().open);
        assertEquals(
            'Installation successful!', getToast().textContent?.trim());
      });

  test(
      'display split button with update options only for manifest apps',
      async () => {
        const apps = [
          createBundleInstalledAppInfo(),
          createProxyInstalledAppInfo(),
          createManifestInstalledAppInfo(),
        ];
        handler.setResultFor('getInstalledAppsInfo', Promise.resolve({apps}));

        createApp(/*devModeEnabled=*/ true);
        await handler.whenCalled('getInstalledAppsInfo');
        await microtasksFinished();

        const items = getListItems();
        assertEquals(3, items.length);

        // Local Bundle App: no split button or update options button, no copy
        // button
        assertFalse(!!items[0]!.shadowRoot.querySelector('#split-button'));
        assertFalse(
            !!items[0]!.shadowRoot.querySelector('#update-options-btn'));
        assertFalse(!!items[0]!.shadowRoot.querySelector('#copy-btn'));
        assertTrue(!!items[0]!.shadowRoot.querySelector('#update-btn'));

        // Proxy App: no split button or update options button, no copy button
        assertFalse(!!items[1]!.shadowRoot.querySelector('#split-button'));
        assertFalse(
            !!items[1]!.shadowRoot.querySelector('#update-options-btn'));
        assertFalse(!!items[1]!.shadowRoot.querySelector('#copy-btn'));
        assertTrue(!!items[1]!.shadowRoot.querySelector('#update-btn'));

        // Manifest App: split button, update options button, and copy button
        // present
        const splitButton = items[2]!.shadowRoot.querySelector('#split-button');
        assertTrue(!!splitButton);
        const optionsBtn =
            items[2]!.shadowRoot.querySelector<HTMLButtonElement>(
                '#update-options-btn');
        assertTrue(!!optionsBtn);
        const copyBtn =
            items[2]!.shadowRoot.querySelector<HTMLElement>('#copy-btn');
        assertTrue(!!copyBtn);
      });

  test(
      'clicking copy button copies update manifest url to clipboard',
      async () => {
        let clipboardText = '';
        Object.defineProperty(navigator, 'clipboard', {
          value: {
            writeText: (text: string) => {
              clipboardText = text;
              return Promise.resolve();
            },
            readText: () => Promise.resolve(clipboardText),
          },
          configurable: true,
        });

        await setupManifestInstalledApp();

        const items = getListItems();
        assertEquals(1, items.length);
        const copyButton =
            items[0]!.shadowRoot.querySelector<HTMLElement>('#copy-btn');
        assertTrue(!!copyButton);
        assertEquals('Copy update manifest URL', copyButton.title);
        assertTrue(copyButton.classList.contains('icon-copy-content'));
        assertFalse(copyButton.hasAttribute('iron-icon'));

        copyButton.click();
        await microtasksFinished();

        assertEquals('https://example.com/manifest.json', clipboardText);
        assertEquals('Copied', copyButton.title);
        assertEquals('Copied', copyButton.getAttribute('aria-label'));
        assertEquals('cr:check', copyButton.getAttribute('iron-icon'));
        assertFalse(copyButton.classList.contains('icon-copy-content'));
      });

  function getUpdateOptionsDialog(): IwaDevUpdateOptionsDialogElement|null {
    return app.shadowRoot.querySelector<IwaDevUpdateOptionsDialogElement>(
        '#updateOptionsDialog');
  }

  test('opens update options dialog on button click', async () => {
    handler.setResultFor(
        'parseUpdateManifestFromUrl',
        Promise.resolve({versions: [], channels: []}));
    await setupManifestInstalledApp();

    const items = getListItems();
    const optionsBtn = items[0]!.shadowRoot.querySelector<HTMLButtonElement>(
        '#update-options-btn')!;
    optionsBtn.click();
    const urlArg = await handler.whenCalled('parseUpdateManifestFromUrl');
    assertEquals('https://example.com/manifest.json', urlArg);
    await microtasksFinished();

    const dialog = getUpdateOptionsDialog()!;
    assertTrue(!!dialog);
    assertTrue(dialog.$.dialog.open);
  });

  async function testSetUpdateChannel(
      mojoResult: Promise<void>, expectedToast: string,
      isError: boolean = false) {
    const appInfo = createManifestInstalledAppInfo();
    handler.setResultFor(
        'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
    handler.setResultFor('setUpdateChannel', mojoResult);
    handler.setResultFor(
        'parseUpdateManifestFromUrl',
        Promise.resolve({versions: [], channels: []}));

    createApp(/*devModeEnabled=*/ true);
    await handler.whenCalled('getInstalledAppsInfo');
    await microtasksFinished();

    getListItems()[0]!.dispatchEvent(new CustomEvent('request-update-options', {
      detail: {app: appInfo},
    }));
    await microtasksFinished();

    const dialog = getUpdateOptionsDialog()!;
    assertTrue(!!dialog);
    dialog.dispatchEvent(new CustomEvent('update-options-saved', {
      detail: {app: appInfo, selectedChannel: 'beta'},
    }));

    const [appIdArg, channelArg] = await handler.whenCalled('setUpdateChannel');
    assertEquals(appInfo.appId, appIdArg);
    assertEquals('beta', channelArg);

    await microtasksFinished();
    assertTrue(getToast().open);
    assertEquals(
        isError ? ERROR_TOAST_DURATION_MS : TOAST_DURATION_MS,
        getToast().duration);
    assertEquals(expectedToast, getToast().textContent?.trim());
  }

  test('calls setUpdateChannel on update-options-saved (success)', async () => {
    await testSetUpdateChannel(Promise.resolve(), 'Update options saved');
  });

  test('shows error toast when setUpdateChannel fails', async () => {
    await testSetUpdateChannel(
        Promise.reject({message: 'Channel not found'}),
        'Failed to set update channel: Channel not found', /*isError=*/ true);
  });

  test('shows toast when only pinned version is saved', async () => {
    handler.setResultFor(
        'parseUpdateManifestFromUrl',
        Promise.resolve({versions: [], channels: []}));
    const appInfo = await setupManifestInstalledApp();
    getListItems()[0]!.dispatchEvent(new CustomEvent('request-update-options', {
      detail: {app: appInfo},
    }));
    await microtasksFinished();

    const dialog = getUpdateOptionsDialog()!;
    assertTrue(!!dialog);
    dialog.dispatchEvent(new CustomEvent('update-options-saved', {
      detail: {app: appInfo, pinnedVersion: '1.2.0'},
    }));

    await microtasksFinished();
    assertTrue(getToast().open);
    assertEquals('Update options saved', getToast().textContent?.trim());
    assertEquals('1.2.0', getStoredUpdateOptions(appInfo.appId).pinnedVersion);
  });

  test('shows toast when both channel and version are saved', async () => {
    handler.setResultFor('setUpdateChannel', Promise.resolve());
    handler.setResultFor(
        'parseUpdateManifestFromUrl',
        Promise.resolve({versions: [], channels: []}));
    const appInfo = await setupManifestInstalledApp();
    getListItems()[0]!.dispatchEvent(new CustomEvent('request-update-options', {
      detail: {app: appInfo},
    }));
    await microtasksFinished();

    const dialog = getUpdateOptionsDialog()!;
    assertTrue(!!dialog);
    dialog.dispatchEvent(new CustomEvent('update-options-saved', {
      detail: {
        app: appInfo,
        selectedChannel: 'beta',
        pinnedVersion: '1.2.0',
      },
    }));

    const [appIdArg, channelArg] = await handler.whenCalled('setUpdateChannel');
    assertEquals(appInfo.appId, appIdArg);
    assertEquals('beta', channelArg);

    await microtasksFinished();
    assertTrue(getToast().open);
    assertEquals('Update options saved', getToast().textContent?.trim());
    assertEquals('1.2.0', getStoredUpdateOptions(appInfo.appId).pinnedVersion);
  });

  test('shows toast when allow downgrades is saved', async () => {
    handler.setResultFor(
        'parseUpdateManifestFromUrl',
        Promise.resolve({versions: [], channels: []}));
    const appInfo = await setupManifestInstalledApp();
    getListItems()[0]!.dispatchEvent(new CustomEvent('request-update-options', {
      detail: {app: appInfo},
    }));
    await microtasksFinished();

    const dialog = getUpdateOptionsDialog()!;
    assertTrue(!!dialog);
    dialog.dispatchEvent(new CustomEvent('update-options-saved', {
      detail: {app: appInfo, allowDowngrades: true},
    }));

    await microtasksFinished();
    assertTrue(getToast().open);
    assertEquals('Update options saved', getToast().textContent?.trim());
    assertTrue(getStoredUpdateOptions(appInfo.appId).allowDowngrades);
  });

  test(
      'calls updateManifestInstalledApp with stored pinned version',
      async () => {
        const appInfo = await setupManifestInstalledApp(
            {allowDowngrades: false, pinnedVersion: '2.5.0'});
        handler.setResultFor(
            'updateManifestInstalledApp',
            Promise.resolve({updatedVersion: '2.5.0'}));

        clickUpdateButton();

        const [appId, options] =
            await handler.whenCalled('updateManifestInstalledApp');
        assertEquals(appInfo.appId, appId);
        assertDeepEquals(
            {allowDowngrades: false, pinnedVersion: '2.5.0'}, options);

        await waitForUpdateCompletion();
      });

  test(
      'passes stored update options when opening update options dialog',
      async () => {
        handler.setResultFor(
            'parseUpdateManifestFromUrl',
            Promise.resolve({versions: [], channels: []}));
        const appInfo = await setupManifestInstalledApp(
            {allowDowngrades: true, pinnedVersion: '2.5.0'});

        getListItems()[0]!.dispatchEvent(
            new CustomEvent('request-update-options', {
              detail: {app: appInfo},
            }));
        await microtasksFinished();

        const dialog = getUpdateOptionsDialog()!;
        assertTrue(!!dialog);
        assertTrue(dialog.$.dialog.open);
        assertEquals('2.5.0', dialog.currentPinnedVersion);
        assertTrue(dialog.currentAllowDowngrades);
      });

  test(
      'removes stored update options when unpinning version on save',
      async () => {
        handler.setResultFor(
            'parseUpdateManifestFromUrl',
            Promise.resolve({versions: [], channels: []}));
        const appInfo = await setupManifestInstalledApp(
            {allowDowngrades: false, pinnedVersion: '1.2.0'});

        getListItems()[0]!.dispatchEvent(
            new CustomEvent('request-update-options', {
              detail: {app: appInfo},
            }));
        await microtasksFinished();

        const dialog = getUpdateOptionsDialog()!;
        assertTrue(!!dialog);
        dialog.dispatchEvent(new CustomEvent('update-options-saved', {
          detail: {app: appInfo, pinnedVersion: null},
        }));

        await microtasksFinished();
        assertTrue(getToast().open);
        assertEquals('Update options saved', getToast().textContent?.trim());
        assertEquals(
            null,
            window.localStorage.getItem(
                getUpdateOptionsStorageKey(appInfo.appId)));
      });

  test('cleans up stored update options on uninstall', async () => {
    const appInfo = await setupManifestInstalledApp(
        {allowDowngrades: false, pinnedVersion: '1.2.0'});
    handler.setResultFor('uninstallApp', Promise.resolve({success: true}));

    getListItems()[0]!.dispatchEvent(
        new CustomEvent('request-uninstall', {detail: {appId: appInfo.appId}}));
    await handler.whenCalled('uninstallApp');
    await microtasksFinished();

    assertEquals(
        null,
        window.localStorage.getItem(getUpdateOptionsStorageKey(appInfo.appId)));
  });

  test(
      'cleans up stored update options on external onAppUninstalled',
      async () => {
        const appInfo = await setupManifestInstalledApp(
            {allowDowngrades: true, pinnedVersion: '1.2.0'});
        assertTrue(
            window.localStorage.getItem(
                getUpdateOptionsStorageKey(appInfo.appId)) !== null);

        assertTrue(uninstalledListener !== undefined);
        uninstalledListener(appInfo.appId);
        await microtasksFinished();

        assertEquals(0, getListItems().length);
        assertEquals(
            null,
            window.localStorage.getItem(
                getUpdateOptionsStorageKey(appInfo.appId)));
      });

  for (const [triggerName, triggerClick] of [
           ['app icon', clickAppIcon],
           ['app name', clickAppName],
  ] as const) {
    test(`calls launchApp when ${triggerName} clicked`, async () => {
      const appInfo = await setupManifestInstalledApp();
      handler.setResultFor('launchApp', Promise.resolve({success: true}));

      triggerClick();

      const appId = await handler.whenCalled('launchApp');
      assertEquals(appInfo.appId, appId);
      await microtasksFinished();
      assertFalse(getToast().open);
    });

    test(
        `shows error toast when launchApp fails via ${triggerName}`,
        async () => {
          await setupManifestInstalledApp();
          handler.setResultFor('launchApp', Promise.resolve({success: false}));

          triggerClick();

          await handler.whenCalled('launchApp');
          await microtasksFinished();
          assertTrue(getToast().open);
          assertEquals(ERROR_TOAST_DURATION_MS, getToast().duration);
          assertEquals('Failed to launch app.', getToast().textContent?.trim());
        });
  }

  test('hides sub-apps section when app has no sub-apps', async () => {
    await setupManifestInstalledApp();

    const items = getListItems();
    assertEquals(1, items.length);
    assertFalse(!!items[0]!.shadowRoot.querySelector('#sub-apps-section'));
  });

  test(
      'toggles collapsible sub-apps section and renders sub-apps', async () => {
        const appInfo: IwaDevModeAppInfo = {
          ...createProxyInstalledAppInfo(),
          subApps: [
            {appId: 'sub-app-1', name: 'Sub App One'},
            {appId: 'sub-app-2', name: 'Sub App Two'},
          ],
        };
        handler.setResultFor(
            'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
        createApp(/*devModeEnabled=*/ true);
        await handler.whenCalled('getInstalledAppsInfo');
        await microtasksFinished();

        const item = getListItems()[0]!;
        const section = item.shadowRoot.querySelector('#sub-apps-section');
        assertTrue(!!section);

        const toggle = item.shadowRoot.querySelector<HTMLButtonElement>(
            '#sub-apps-toggle');
        assertTrue(!!toggle);
        assertEquals('false', toggle.getAttribute('aria-expanded'));
        assertTrue(toggle.textContent.includes('Sub-apps (2)'));
        assertFalse(!!item.shadowRoot.querySelector('#sub-apps-list'));

        // Expand sub-apps section.
        toggle.click();
        await microtasksFinished();

        assertEquals('true', toggle.getAttribute('aria-expanded'));
        const subAppItems = item.shadowRoot.querySelectorAll('.sub-app-item');
        assertEquals(2, subAppItems.length);
        assertEquals(
            'Sub App One',
            subAppItems[0]!.querySelector('.sub-app-name')
                ?.textContent?.trim());
        assertEquals(
            'Sub App Two',
            subAppItems[1]!.querySelector('.sub-app-name')
                ?.textContent?.trim());

        // Collapse sub-apps section.
        toggle.click();
        await microtasksFinished();

        assertEquals('false', toggle.getAttribute('aria-expanded'));
        assertFalse(!!item.shadowRoot.querySelector('#sub-apps-list'));
      });

  test('launches and uninstalls sub-app from expanded list', async () => {
    const appInfo: IwaDevModeAppInfo = {
      ...createProxyInstalledAppInfo(),
      subApps: [
        {appId: 'sub-app-1', name: 'Sub App One'},
      ],
    };
    handler.setResultFor(
        'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
    handler.setResultFor('uninstallApp', Promise.resolve({success: true}));
    createApp(/*devModeEnabled=*/ true);
    await handler.whenCalled('getInstalledAppsInfo');
    await microtasksFinished();

    const item = getListItems()[0]!;
    const toggle =
        item.shadowRoot.querySelector<HTMLButtonElement>('#sub-apps-toggle')!;
    toggle.click();
    await microtasksFinished();

    for (const selector of ['.sub-app-icon-circle', '.sub-app-name']) {
      handler.resetResolver('launchApp');
      handler.setResultFor('launchApp', Promise.resolve({success: true}));
      const launchTarget = item.shadowRoot.querySelector<HTMLElement>(selector);
      assertTrue(!!launchTarget);
      launchTarget.click();
      const launchedAppId = await handler.whenCalled('launchApp');
      assertEquals('sub-app-1', launchedAppId);
    }

    const subAppUninstallBtn =
        item.shadowRoot.querySelector<HTMLElement>('.sub-app-uninstall-btn');
    assertTrue(!!subAppUninstallBtn);
    subAppUninstallBtn.click();
    const uninstalledAppId = await handler.whenCalled('uninstallApp');
    assertEquals('sub-app-1', uninstalledAppId);
  });

  test('updates sub-apps list when parent app is updated', async () => {
    const parentApp = createProxyInstalledAppInfo();
    handler.setResultFor(
        'getInstalledAppsInfo', Promise.resolve({apps: [parentApp]}));
    createApp(/*devModeEnabled=*/ true);
    await handler.whenCalled('getInstalledAppsInfo');
    await microtasksFinished();

    const item = getListItems()[0]!;
    assertFalse(!!item.shadowRoot.querySelector('#sub-apps-section'));

    assertTrue(!!updatedListener);
    updatedListener({
      ...parentApp,
      subApps: [
        {appId: 'sub-app-1', name: 'Sub App One'},
      ],
    });
    await microtasksFinished();

    const toggle =
        item.shadowRoot.querySelector<HTMLButtonElement>('#sub-apps-toggle');
    assertTrue(!!toggle);
    assertTrue(toggle.textContent.includes('Sub-apps (1)'));
    toggle.click();
    await microtasksFinished();
    assertEquals(
        'Sub App One',
        item.shadowRoot.querySelector('.sub-app-name')?.textContent?.trim());

    // Removing all sub-apps hides the section and resets expanded state.
    updatedListener({
      ...parentApp,
      subApps: [],
    });
    await microtasksFinished();
    assertFalse(!!item.shadowRoot.querySelector('#sub-apps-section'));

    // Adding a sub-app again renders the section collapsed by default.
    updatedListener({
      ...parentApp,
      subApps: [
        {appId: 'sub-app-2', name: 'Sub App Two'},
      ],
    });
    await microtasksFinished();
    assertEquals(
        'false',
        item.shadowRoot.querySelector('#sub-apps-toggle')
            ?.getAttribute('aria-expanded'));
  });

  test(
      'renders pending update notice strip with Close windows button, ' +
          'keeping version in header and updating on restage',
      async () => {
        const appInfo = await setupManifestInstalledApp();
        const item = getListItems()[0]!;

        // Normal version badge when no pending update.
        assertEquals(
            'v1.0.0',
            item.shadowRoot.querySelector('#version')?.textContent?.trim());
        assertFalse(!!getPendingUpdateNotice());
        assertFalse(!!getApplyPendingUpdateButton());

        // Pending update keeps #version in #header and shows the notice strip
        // with Close windows button.
        assertTrue(!!updatedListener);
        updatedListener({
          ...appInfo,
          pendingUpdateVersion: '2.0.0',
        });
        await microtasksFinished();

        assertEquals(
            'v1.0.0',
            item.shadowRoot.querySelector('#version')?.textContent?.trim());
        const notice = getPendingUpdateNotice();
        assertTrue(!!notice);
        assertEquals(
            'v2.0.0 ready — Close open app windows to apply.',
            getPendingUpdateNoticeMessage());

        const applyBtn = getApplyPendingUpdateButton();
        assertTrue(!!applyBtn);
        assertEquals('pending-update-notice', applyBtn.parentElement?.id);
        assertEquals('Close windows', applyBtn.textContent?.trim());
        assertEquals(
            'Close windows to apply v2.0.0 for Test Manifest App',
            applyBtn.title);
        assertEquals(
            'Close windows to apply v2.0.0 for Test Manifest App',
            applyBtn.getAttribute('aria-label'));
        assertFalse(applyBtn.disabled);

        // Re-staging a newer build updates notice text and button labels.
        updatedListener({
          ...appInfo,
          pendingUpdateVersion: '3.0.0',
        });
        await microtasksFinished();

        assertEquals(
            'v1.0.0',
            item.shadowRoot.querySelector('#version')?.textContent?.trim());
        assertEquals(
            'v3.0.0 ready — Close open app windows to apply.',
            getPendingUpdateNoticeMessage());
        assertEquals('Close windows', applyBtn.textContent?.trim());
        assertEquals(
            'Close windows to apply v3.0.0 for Test Manifest App',
            applyBtn.title);
        assertEquals(
            'Close windows to apply v3.0.0 for Test Manifest App',
            applyBtn.getAttribute('aria-label'));

        // Clearing pendingUpdateVersion (e.g. manual window close) removes the
        // notice strip while keeping #version in #header.
        updatedListener({
          ...appInfo,
          pendingUpdateVersion: null,
        });
        await microtasksFinished();

        assertFalse(!!getPendingUpdateNotice());
        assertFalse(!!getApplyPendingUpdateButton());
        assertEquals(
            'v1.0.0',
            item.shadowRoot.querySelector('#version')?.textContent?.trim());
      });

  test(
      'shows Close windows toast action on pendingUpdateVersion and ' +
          'invokes applyPendingUpdate on click',
      async () => {
        const appInfo = await setupManifestInstalledApp();
        const item = getListItems()[0]!;
        handler.setResultFor(
            'updateManifestInstalledApp',
            Promise.resolve({pendingUpdateVersion: '2.0.0'}));
        handler.setResultFor('applyPendingUpdate', Promise.resolve());

        clickUpdateButton();
        await handler.whenCalled('updateManifestInstalledApp');
        assertTrue(!!updatedListener);
        updatedListener({
          ...appInfo,
          pendingUpdateVersion: '2.0.0',
        });
        await waitForUpdateCompletion();

        assertTrue(getToast().open);
        assertEquals(ERROR_TOAST_DURATION_MS, getToast().duration);
        assertEquals(
            'Update for Test Manifest App to v2.0.0 ready. ' +
                'Close app windows to apply.',
            getToastMessage());

        const actionBtn = getToastActionButton();
        assertTrue(!!actionBtn);
        assertEquals('Close windows', actionBtn.textContent?.trim());

        actionBtn.click();
        await microtasksFinished();

        assertFalse(getToast().open);
        assertFalse(!!getToastActionButton());
        const calledAppId = await handler.whenCalled('applyPendingUpdate');
        assertEquals(appInfo.appId, calledAppId);

        assertEquals(
            'v1.0.0',
            item.shadowRoot.querySelector('#version')?.textContent?.trim());
        assertTrue(!!getPendingUpdateNotice());
        assertEquals(
            'v2.0.0 ready — Close open app windows to apply.',
            getPendingUpdateNoticeMessage());

        const applyBtn = getApplyPendingUpdateButton();
        assertTrue(!!applyBtn);
        assertTrue(applyBtn.disabled);
        assertEquals('Applying…', applyBtn.textContent?.trim());
        assertEquals('Applying v2.0.0 for Test Manifest App', applyBtn.title);
        assertEquals(
            'Applying v2.0.0 for Test Manifest App',
            applyBtn.getAttribute('aria-label'));
        assertTrue(getUpdateButton().disabled);
        assertTrue(getUpdateOptionsButton().disabled);
      });

  test(
      'clears toast action on subsequent toast, update completion, and ' +
          'uninstall',
      async () => {
        const appInfo = await setupManifestInstalledApp();
        handler.setResultFor(
            'updateManifestInstalledApp',
            Promise.resolve({pendingUpdateVersion: '2.0.0'}));
        handler.setResultFor('launchApp', Promise.resolve({success: false}));

        // Trigger Close windows toast action.
        clickUpdateButton();
        await handler.whenCalled('updateManifestInstalledApp');
        assertTrue(!!updatedListener);
        updatedListener({...appInfo, pendingUpdateVersion: '2.0.0'});
        await waitForUpdateCompletion();
        assertTrue(getToast().open);
        assertTrue(!!getToastActionButton());

        // Subsequent toast without action clears the action button.
        clickAppName();
        await handler.whenCalled('launchApp');
        await microtasksFinished();
        assertTrue(getToast().open);
        assertEquals('Failed to launch app.', getToastMessage());
        assertFalse(!!getToastActionButton());

        // Re-trigger Close windows toast action, then clear pending update
        // without version bump -> hides stale toast and clears action.
        handler.resetResolver('updateManifestInstalledApp');
        handler.setResultFor(
            'updateManifestInstalledApp',
            Promise.resolve({pendingUpdateVersion: '2.0.0'}));
        clickUpdateButton();
        await handler.whenCalled('updateManifestInstalledApp');
        await waitForUpdateCompletion();
        assertTrue(getToast().open);
        assertTrue(!!getToastActionButton());

        updatedListener({...appInfo, pendingUpdateVersion: null});
        await microtasksFinished();
        assertFalse(getToast().open);
        assertFalse(!!getToastActionButton());

        // Re-trigger Close windows toast action, then uninstall app -> hides
        // stale toast and clears action.
        handler.resetResolver('updateManifestInstalledApp');
        handler.setResultFor(
            'updateManifestInstalledApp',
            Promise.resolve({pendingUpdateVersion: '2.0.0'}));
        clickUpdateButton();
        await handler.whenCalled('updateManifestInstalledApp');
        updatedListener({...appInfo, pendingUpdateVersion: '2.0.0'});
        await waitForUpdateCompletion();
        assertTrue(getToast().open);
        assertTrue(!!getToastActionButton());

        assertTrue(!!uninstalledListener);
        uninstalledListener(appInfo.appId);
        await microtasksFinished();
        assertFalse(getToast().open);
        assertFalse(!!getToastActionButton());
      });

  test(
      'clicking Close windows in notice calls applyPendingUpdate, disables ' +
          'update controls, and shows toast on async completion',
      async () => {
        const appInfo: IwaDevModeAppInfo = {
          ...createManifestInstalledAppInfo(),
          pendingUpdateVersion: '2.0.0',
        };
        handler.setResultFor(
            'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
        handler.setResultFor('applyPendingUpdate', Promise.resolve());
        createApp(/*devModeEnabled=*/ true);
        await handler.whenCalled('getInstalledAppsInfo');
        await microtasksFinished();

        const item = getListItems()[0]!;
        assertEquals(
            'v1.0.0',
            item.shadowRoot.querySelector('#version')?.textContent?.trim());
        assertTrue(!!getPendingUpdateNotice());
        assertEquals(
            'v2.0.0 ready — Close open app windows to apply.',
            getPendingUpdateNoticeMessage());

        const applyBtn = getApplyPendingUpdateButton();
        assertTrue(!!applyBtn);
        assertFalse(applyBtn.disabled);
        assertEquals('Close windows', applyBtn.textContent?.trim());
        assertFalse(getUpdateButton().disabled);
        assertFalse(getUpdateOptionsButton().disabled);

        applyBtn.click();
        await microtasksFinished();

        // Disables immediately, switches to Applying… state, and disables
        // update controls so apply & update checks cannot race.
        assertTrue(applyBtn.disabled);
        assertEquals('Applying…', applyBtn.textContent?.trim());
        assertEquals('Applying v2.0.0 for Test Manifest App', applyBtn.title);
        assertEquals(
            'Applying v2.0.0 for Test Manifest App',
            applyBtn.getAttribute('aria-label'));
        assertTrue(getUpdateButton().disabled);
        assertTrue(getUpdateOptionsButton().disabled);
        const calledAppId = await handler.whenCalled('applyPendingUpdate');
        assertEquals(appInfo.appId, calledAppId);
        assertEquals(1, handler.getCallCount('applyPendingUpdate'));

        // Second click while applying does nothing.
        applyBtn.click();
        await microtasksFinished();
        assertEquals(1, handler.getCallCount('applyPendingUpdate'));

        // Async update completes -> notice strip disappears, #version updates,
        // update controls re-enable, and toast shows.
        assertTrue(!!updatedListener);
        updatedListener({
          ...appInfo,
          installedVersion: '2.0.0',
          pendingUpdateVersion: null,
        });
        await microtasksFinished();

        assertFalse(!!getPendingUpdateNotice());
        assertFalse(!!getApplyPendingUpdateButton());
        assertFalse(getUpdateButton().disabled);
        assertFalse(getUpdateOptionsButton().disabled);
        assertEquals(
            'v2.0.0',
            item.shadowRoot.querySelector('#version')?.textContent?.trim());
        assertTrue(getToast().open);
        assertEquals(TOAST_DURATION_MS, getToast().duration);
        assertFalse(!!getToastActionButton());
        assertEquals('Updated Test Manifest App to v2.0.0.', getToastMessage());
      });

  test(
      'disables Close windows button while update check is in progress',
      async () => {
        let resolveUpdate!: (result: UpdateResult) => void;
        const updatePromise = new Promise<UpdateResult>(resolve => {
          resolveUpdate = resolve;
        });
        const appInfo: IwaDevModeAppInfo = {
          ...createManifestInstalledAppInfo(),
          pendingUpdateVersion: '2.0.0',
        };
        handler.setResultFor(
            'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
        handler.setResultFor('updateManifestInstalledApp', updatePromise);
        createApp(/*devModeEnabled=*/ true);
        await handler.whenCalled('getInstalledAppsInfo');
        await microtasksFinished();

        const applyBtn = getApplyPendingUpdateButton();
        assertTrue(!!applyBtn);
        assertFalse(applyBtn.disabled);
        assertFalse(getUpdateButton().disabled);
        assertFalse(getUpdateOptionsButton().disabled);

        clickUpdateButton();
        await microtasksFinished();

        assertTrue(applyBtn.disabled);
        assertEquals('Close windows', applyBtn.textContent?.trim());
        assertTrue(getUpdateButton().disabled);
        assertTrue(getUpdateOptionsButton().disabled);

        resolveUpdate({noUpdateFound: {}});
        await waitForUpdateCompletion();

        assertFalse(applyBtn.disabled);
        assertFalse(getUpdateButton().disabled);
        assertFalse(getUpdateOptionsButton().disabled);
      });

  test(
      'dismisses stale Close windows toast and blocks apply while updating',
      async () => {
        const appInfo = await setupManifestInstalledApp();
        handler.setResultFor(
            'updateManifestInstalledApp',
            Promise.resolve({pendingUpdateVersion: '2.0.0'}));
        handler.setResultFor('applyPendingUpdate', Promise.resolve());

        clickUpdateButton();
        await waitForUpdateCompletion();
        assertTrue(getToast().open);
        assertEquals(
            'Update for Test Manifest App to v2.0.0 ready. ' +
                'Close app windows to apply.',
            getToastMessage());
        assertTrue(!!getToastActionButton());

        assertTrue(!!updatedListener);
        updatedListener({...appInfo, pendingUpdateVersion: '2.0.0'});
        await microtasksFinished();

        let resolveSecondUpdate!: (result: UpdateResult) => void;
        handler.setResultFor(
            'updateManifestInstalledApp', new Promise<UpdateResult>(resolve => {
              resolveSecondUpdate = resolve;
            }));

        clickUpdateButton();
        await microtasksFinished();

        assertFalse(getToast().open);
        assertFalse(!!getToastActionButton());

        // Even if an apply-pending-update event fires while updating, it is
        // ignored until the update check completes.
        const item = getListItems()[0];
        assertTrue(!!item);
        item.fire('apply-pending-update', {appId: appInfo.appId});
        await microtasksFinished();
        assertEquals(0, handler.getCallCount('applyPendingUpdate'));

        resolveSecondUpdate({noUpdateFound: {}});
        await waitForUpdateCompletion();
      });

  test(
      'disables non-manifest update button while applying pending update',
      async () => {
        const appInfo: IwaDevModeAppInfo = {
          ...createProxyInstalledAppInfo(),
          pendingUpdateVersion: '2.0.0',
        };
        handler.setResultFor(
            'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
        handler.setResultFor('applyPendingUpdate', Promise.resolve());
        createApp(/*devModeEnabled=*/ true);
        await handler.whenCalled('getInstalledAppsInfo');
        await microtasksFinished();

        const applyBtn = getApplyPendingUpdateButton();
        assertTrue(!!applyBtn);
        assertFalse(getUpdateButton().disabled);

        applyBtn.click();
        await microtasksFinished();

        assertTrue(applyBtn.disabled);
        assertTrue(getUpdateButton().disabled);

        assertTrue(!!updatedListener);
        updatedListener({
          ...appInfo,
          installedVersion: '2.0.0',
          pendingUpdateVersion: null,
        });
        await microtasksFinished();

        assertFalse(!!getApplyPendingUpdateButton());
        assertFalse(getUpdateButton().disabled);
      });

  test(
      'shows error toast and re-enables buttons if applyPendingUpdate rejects',
      async () => {
        const appInfo: IwaDevModeAppInfo = {
          ...createManifestInstalledAppInfo(),
          pendingUpdateVersion: '2.0.0',
        };
        handler.setResultFor(
            'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
        handler.setResultFor('applyPendingUpdate', Promise.reject({
          code: Code.kFailedPrecondition,
          message: 'No pending update for this app.',
        }));
        createApp(/*devModeEnabled=*/ true);
        await handler.whenCalled('getInstalledAppsInfo');
        await microtasksFinished();

        const applyBtn = getApplyPendingUpdateButton();
        assertTrue(!!applyBtn);
        applyBtn.click();

        await handler.whenCalled('applyPendingUpdate');
        await microtasksFinished();

        assertFalse(applyBtn.disabled);
        assertEquals('Close windows', applyBtn.textContent?.trim());
        assertEquals(
            'Close windows to apply v2.0.0 for Test Manifest App',
            applyBtn.title);
        assertEquals(
            'Close windows to apply v2.0.0 for Test Manifest App',
            applyBtn.getAttribute('aria-label'));
        assertFalse(getUpdateButton().disabled);
        assertFalse(getUpdateOptionsButton().disabled);
        assertTrue(getToast().open);
        assertEquals(ERROR_TOAST_DURATION_MS, getToast().duration);
        assertFalse(!!getToastActionButton());
        assertEquals(
            'Update failed for Test Manifest App: ' +
                'No pending update for this app.',
            getToastMessage());
      });

  test(
      'suppresses error toast and clears applying state when ' +
          'applyPendingUpdate rejects with kAborted before onAppUninstalled',
      async () => {
        const appInfo: IwaDevModeAppInfo = {
          ...createManifestInstalledAppInfo(),
          pendingUpdateVersion: '2.0.0',
        };
        handler.setResultFor(
            'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
        handler.setResultFor('applyPendingUpdate', Promise.reject({
          code: Code.kAborted,
          message: 'App was uninstalled.',
        }));
        createApp(/*devModeEnabled=*/ true);
        await handler.whenCalled('getInstalledAppsInfo');
        await microtasksFinished();

        const applyBtn = getApplyPendingUpdateButton();
        assertTrue(!!applyBtn);
        applyBtn.click();

        await handler.whenCalled('applyPendingUpdate');
        await microtasksFinished();

        assertEquals(1, getListItems().length);
        assertFalse(applyBtn.disabled);
        assertEquals('Close windows', applyBtn.textContent?.trim());
        assertFalse(getUpdateButton().disabled);
        assertFalse(getUpdateOptionsButton().disabled);
        assertFalse(getToast().open);
      });

  test(
      'surfaces async onUpdateApplyFailed as dismissible error toast',
      async () => {
        const appInfo: IwaDevModeAppInfo = {
          ...createManifestInstalledAppInfo(),
          pendingUpdateVersion: '2.0.0',
        };
        handler.setResultFor(
            'getInstalledAppsInfo', Promise.resolve({apps: [appInfo]}));
        handler.setResultFor('applyPendingUpdate', Promise.resolve());
        createApp(/*devModeEnabled=*/ true);
        await handler.whenCalled('getInstalledAppsInfo');
        await microtasksFinished();

        const item = getListItems()[0]!;
        const applyBtn = getApplyPendingUpdateButton()!;
        applyBtn.click();
        await handler.whenCalled('applyPendingUpdate');
        await microtasksFinished();

        // Backend clears pendingUpdateVersion on failure via onAppUpdated, then
        // pushes onUpdateApplyFailed.
        assertTrue(!!updatedListener);
        assertTrue(!!updateApplyFailedListener);
        updatedListener({
          ...appInfo,
          pendingUpdateVersion: null,
        });
        updateApplyFailedListener(appInfo.appId, 'Corrupted web bundle');
        await microtasksFinished();

        assertFalse(!!getPendingUpdateNotice());
        assertFalse(!!getApplyPendingUpdateButton());
        assertFalse(getUpdateButton().disabled);
        assertFalse(getUpdateOptionsButton().disabled);
        assertEquals(
            'v1.0.0',
            item.shadowRoot.querySelector('#version')?.textContent?.trim());
        assertTrue(getToast().open);
        assertEquals(ERROR_TOAST_DURATION_MS, getToast().duration);
        assertFalse(!!getToastActionButton());
        assertEquals(
            'Update failed for Test Manifest App: Corrupted web bundle',
            getToastMessage());
        const closeBtn = getToastCloseButton();
        assertTrue(!!closeBtn);
        closeBtn.click();
        await microtasksFinished();
        assertFalse(getToast().open);
      });

  test(
      'apply failure during MIN_UPDATE_DELAY_MS does not show stale ' +
          'pending window close toast',
      async () => {
        const appInfo = await setupManifestInstalledApp();
        handler.setResultFor(
            'updateManifestInstalledApp',
            Promise.resolve({pendingUpdateVersion: '2.0.0'}));

        clickUpdateButton();
        await handler.whenCalled('updateManifestInstalledApp');

        assertTrue(!!updatedListener);
        assertTrue(!!updateApplyFailedListener);
        updatedListener({
          ...appInfo,
          pendingUpdateVersion: '2.0.0',
        });
        updatedListener({
          ...appInfo,
          pendingUpdateVersion: null,
        });
        updateApplyFailedListener(appInfo.appId, 'Corrupted web bundle');
        await microtasksFinished();

        await waitForUpdateCompletion();
        assertTrue(getToast().open);
        assertEquals(ERROR_TOAST_DURATION_MS, getToast().duration);
        assertFalse(!!getToastActionButton());
        assertEquals(
            'Update failed for Test Manifest App: Corrupted web bundle',
            getToastMessage());
      });

  test(
      'app finishing update during MIN_UPDATE_DELAY_MS does not show stale ' +
          'pending window close toast',
      async () => {
        const appInfo = await setupManifestInstalledApp();
        handler.setResultFor(
            'updateManifestInstalledApp',
            Promise.resolve({pendingUpdateVersion: '2.0.0'}));

        clickUpdateButton();
        await handler.whenCalled('updateManifestInstalledApp');

        // Pending update is prepared and finishes applying before
        // MIN_UPDATE_DELAY_MS elapses.
        assertTrue(!!updatedListener);
        updatedListener({
          ...appInfo,
          pendingUpdateVersion: '2.0.0',
        });
        updatedListener({
          ...appInfo,
          installedVersion: '2.0.0',
          pendingUpdateVersion: null,
        });
        await microtasksFinished();

        await waitForUpdateCompletion();
        assertTrue(getToast().open);
        assertEquals('Updated Test Manifest App to v2.0.0.', getToastMessage());
        assertFalse(!!getToastActionButton());
        assertFalse(!!getPendingUpdateNotice());
        assertFalse(!!getApplyPendingUpdateButton());
      });
});

suite('storage helpers', () => {
  const testAppId = 'test-storage-app-id';

  teardown(() => {
    window.localStorage.removeItem(getUpdateOptionsStorageKey(testAppId));
  });

  test('removes item from localStorage when options match default', () => {
    saveStoredUpdateOptions(
        testAppId, {allowDowngrades: false, pinnedVersion: '1.0.0'});
    assertTrue(
        window.localStorage.getItem(getUpdateOptionsStorageKey(testAppId)) !==
        null);

    saveStoredUpdateOptions(
        testAppId, {allowDowngrades: false, pinnedVersion: null});
    assertEquals(
        null,
        window.localStorage.getItem(getUpdateOptionsStorageKey(testAppId)));
  });

  test('handles corrupted or missing localStorage gracefully', () => {
    window.localStorage.setItem(
        getUpdateOptionsStorageKey(testAppId), 'invalid-json');
    assertDeepEquals(
        {allowDowngrades: false, pinnedVersion: null},
        getStoredUpdateOptions(testAppId));
  });
});
