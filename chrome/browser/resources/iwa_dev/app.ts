// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/strings.m.js';
import './installed_app_list_item.js';
import './install_dialog.js';
import './update_options_dialog.js';
import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/cr_elements/icons.html.js';
import '//resources/cr_elements/cr_toast/cr_toast.js';
import '//resources/cr_elements/cr_toggle/cr_toggle.js';

import type {CrToastElement} from '//resources/cr_elements/cr_toast/cr_toast.js';
import {assertNotReached, assertNotReachedCase} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {Empty} from '//resources/mojo/mojo/public/mojom/base/empty.mojom-webui.js';
import {Code} from '//resources/mojo/mojo/public/mojom/base/error.mojom-webui.js';
import type {Url} from '//resources/mojo/url/mojom/url.mojom-webui.js';

import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';
import type {IwaDevInstallDialogElement} from './install_dialog.js';
import type {BrowserProxy, IwaDevModeAppInfo, UpdateInfo, UpdateManifest, UpdateManifestOptions, UpdateResult} from './iwa_dev.mojom-webui.js';
import {browserProxyFactory, UpdateResultFieldTags, whichUpdateResult} from './iwa_dev.mojom-webui.js';
import {getCss as getSharedCss} from './shared_style.css.js';
import type {UpdateOptionsSavedEventDetail} from './update_options_dialog.js';

export const MIN_UPDATE_DELAY_MS = 750;
export const TOAST_DURATION_MS = 3000;
export const ERROR_TOAST_DURATION_MS = 10000;

export const DEFAULT_UPDATE_OPTIONS: UpdateManifestOptions = {
  allowDowngrades: false,
  pinnedVersion: null,
};

export function getUpdateOptionsStorageKey(appId: string): string {
  return `iwa-dev-update-options-${appId}`;
}

export function getStoredUpdateOptions(appId: string): UpdateManifestOptions {
  try {
    const raw = window.localStorage.getItem(getUpdateOptionsStorageKey(appId));
    return raw ? {...DEFAULT_UPDATE_OPTIONS, ...JSON.parse(raw)} :
                 {...DEFAULT_UPDATE_OPTIONS};
  } catch (err) {
    console.warn('Failed to read stored update options:', err);
    return {...DEFAULT_UPDATE_OPTIONS};
  }
}

export function removeStoredUpdateOptions(appId: string) {
  try {
    window.localStorage.removeItem(getUpdateOptionsStorageKey(appId));
  } catch (err) {
    console.warn('Failed to remove stored update options:', err);
  }
}

export function saveStoredUpdateOptions(
    appId: string, options: UpdateManifestOptions) {
  if (!options.pinnedVersion && !options.allowDowngrades) {
    removeStoredUpdateOptions(appId);
    return;
  }
  try {
    window.localStorage.setItem(
        getUpdateOptionsStorageKey(appId), JSON.stringify(options));
  } catch (err) {
    console.warn('Failed to save stored update options:', err);
  }
}

export class IwaDevAppElement extends CrLitElement {
  static get is() {
    return 'iwa-dev-app';
  }

  static override get styles() {
    return [
      getSharedCss(),
      getCss(),
    ];
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      devModeToggleChecked_: {type: Boolean, state: true},
      installedApps_: {type: Array},
      hasFetchedApps_: {type: Boolean, state: true},
      updatingAppIds_: {type: Array, state: true},
      toastMessage_: {type: String, state: true},
      selectedAppForUpdateOptions_: {type: Object, state: true},
    };
  }

  protected readonly iwaEnabled_: boolean =
      loadTimeData.getBoolean('isIwaEnabled');
  protected readonly devModeEnabled_: boolean =
      loadTimeData.getBoolean('isIwaDevModeEnabled');
  protected accessor devModeToggleChecked_: boolean =
      loadTimeData.getBoolean('isIwaDevModeEnabled');
  protected readonly devToolsRestrictedByAdmin_: boolean =
      loadTimeData.getBoolean('isDevToolsRestrictedByAdmin');
  protected accessor installedApps_: IwaDevModeAppInfo[] = [];
  protected accessor hasFetchedApps_: boolean = false;
  protected accessor toastMessage_: string = '';
  protected accessor updatingAppIds_: string[] = [];
  protected accessor selectedAppForUpdateOptions_: IwaDevModeAppInfo|null =
      null;
  private browserProxy_: BrowserProxy = browserProxyFactory.getInstance();
  private listenerIds_: number[] = [];

  protected async onRequestUpdate_(e: CustomEvent<{app: IwaDevModeAppInfo}>) {
    const app = e.detail.app;
    this.updatingAppIds_ = [...this.updatingAppIds_, app.appId];
    const startTime = Date.now();
    try {
      const outcome = await this.runAppUpdate_(app);
      if (!outcome) {
        return;
      }

      const remainingDelayMs = MIN_UPDATE_DELAY_MS - (Date.now() - startTime);
      if (remainingDelayMs > 0) {
        await new Promise(resolve => setTimeout(resolve, remainingDelayMs));
      }
      this.showToast_(outcome.message, outcome.isError);
    } finally {
      this.updatingAppIds_ =
          this.updatingAppIds_.filter(id => id !== app.appId);
    }
  }

  private triggerAppUpdate_(app: IwaDevModeAppInfo): Promise<UpdateResult> {
    if (app.source.proxyOrigin) {
      return this.browserProxy_.handler.updateDevProxyInstalledApp(app.appId);
    }
    if (app.source.bundlePath) {
      return this.browserProxy_.handler.selectAndUpdateAppFromLocalWebBundle(
          app.appId);
    }
    if (app.source.updateInfo) {
      return this.browserProxy_.handler.updateManifestInstalledApp(
          app.appId, getStoredUpdateOptions(app.appId));
    }
    assertNotReached();
  }

  private async runAppUpdate_(app: IwaDevModeAppInfo):
      Promise<{message: string, isError: boolean}|null> {
    const updatePromise = this.triggerAppUpdate_(app);
    let result: UpdateResult;
    try {
      result = await updatePromise;
    } catch (err: unknown) {
      if (app.source.bundlePath &&
          (err as {code?: Code})?.code === Code.kCancelled) {
        return null;
      }
      const errorMsg = (err as {message?: string})?.message || String(err);
      return {
        message: `Update failed: ${errorMsg}`,
        isError: true,
      };
    }
    const tag = whichUpdateResult(result);
    switch (tag) {
      case UpdateResultFieldTags.UPDATED_VERSION:
        return {
          message: `Updated ${app.name} to v${result.updatedVersion!}.`,
          isError: false,
        };
      case UpdateResultFieldTags.NO_UPDATE_FOUND:
        return {
          message: 'App is already up to date.',
          isError: false,
        };
      default:
        assertNotReachedCase(tag);
    }
  }

  protected onCloseToastClick_() {
    this.shadowRoot.querySelector<CrToastElement>('#toast')!.hide();
  }

  private showToast_(message: string, isError: boolean = false) {
    this.toastMessage_ = message;
    const toast = this.shadowRoot.querySelector<CrToastElement>('#toast')!;
    toast.duration = isError ? ERROR_TOAST_DURATION_MS : TOAST_DURATION_MS;
    toast.show();
  }

  protected async onRequestLaunch_(e: CustomEvent<{appId: string}>) {
    const result = await this.browserProxy_.handler.launchApp(e.detail.appId);
    if (!result.success) {
      this.showToast_('Failed to launch app.', /*isError=*/ true);
    }
  }

  protected async onRequestUninstall_(e: CustomEvent<{appId: string}>) {
    const result =
        await this.browserProxy_.handler.uninstallApp(e.detail.appId);
    if (result.success) {
      removeStoredUpdateOptions(e.detail.appId);
    }
  }

  protected onRequestUpdateOptions_(e: CustomEvent<{app: IwaDevModeAppInfo}>) {
    this.selectedAppForUpdateOptions_ = e.detail.app;
  }

  protected onUpdateOptionsDialogClose_() {
    this.selectedAppForUpdateOptions_ = null;
  }

  protected getPinnedVersion_(appId: string): string|null {
    return getStoredUpdateOptions(appId).pinnedVersion;
  }

  protected getAllowDowngrades_(appId: string): boolean {
    return getStoredUpdateOptions(appId).allowDowngrades;
  }

  protected async onUpdateOptionsSaved_(
      e: CustomEvent<UpdateOptionsSavedEventDetail>) {
    const {app, selectedChannel, pinnedVersion, allowDowngrades} = e.detail;

    if (pinnedVersion !== undefined || allowDowngrades !== undefined) {
      const options = getStoredUpdateOptions(app.appId);
      if (pinnedVersion !== undefined) {
        options.pinnedVersion = pinnedVersion;
      }
      if (allowDowngrades !== undefined) {
        options.allowDowngrades = allowDowngrades;
      }
      saveStoredUpdateOptions(app.appId, options);
    }

    try {
      if (selectedChannel) {
        await this.browserProxy_.handler.setUpdateChannel(
            app.appId, selectedChannel);
      }
      this.showToast_('Update options saved');
    } catch (err) {
      const errorMsg = (err as {message?: string})?.message || String(err);
      this.showToast_(
          `Failed to set update channel: ${errorMsg}`, /*isError=*/ true);
    }
  }

  protected onOpenInstallDialogClick_() {
    this.shadowRoot.querySelector<IwaDevInstallDialogElement>(
                       '#installDialog')!.showDialog();
  }

  protected async onDevModeToggleChange_(e: CustomEvent<boolean>) {
    this.devModeToggleChecked_ = e.detail;
    await this.browserProxy_.handler.setIwaDevModeEnabled(
        this.devModeToggleChecked_);
  }

  protected onRelaunchClick_() {
    this.browserProxy_.handler.restartBrowser();
  }

  protected getDevModeToggleTooltip_(): string {
    return this.iwaEnabled_ ? '' : 'Enable Isolated Web Apps flag first.';
  }

  protected async onRequestInstallFromDevProxy_(e: CustomEvent<{url: Url}>) {
    await this.processInstallRequest_(
        this.browserProxy_.handler.installAppFromDevProxy(e.detail.url));
  }

  protected async onRequestInstallFromLocalBundle_() {
    await this.processInstallRequest_(
        this.browserProxy_.handler.installStagedLocalWebBundle());
  }

  protected onRequestParseUpdateManifestFromUrl_(e: CustomEvent<{
    url: Url,
    callback: (result: {success?: UpdateManifest, error?: string}) => void,
  }>) {
    this.browserProxy_.handler.parseUpdateManifestFromUrl(e.detail.url)
        .then((success: UpdateManifest) => e.detail.callback({success}))
        .catch(err => {
          e.detail.callback(
              {error: (err as {message?: string})?.message || String(err)});
        });
  }

  protected async onRequestInstallFromUpdateManifest_(e: CustomEvent<{
    webBundleUrl: Url,
    updateInfo: UpdateInfo,
  }>) {
    await this.processInstallRequest_(
        this.browserProxy_.handler.installAppFromUpdateManifest(
            e.detail.webBundleUrl, e.detail.updateInfo));
  }

  private processInstallRequest_(installPromise: Promise<Empty>) {
    const dialog = this.shadowRoot.querySelector<IwaDevInstallDialogElement>(
        '#installDialog')!;
    dialog.startInstallation();

    return installPromise
        .then(() => {
          dialog.onInstallationFinished(null);
          this.showToast_('Installation successful!');
        })
        .catch(err => {
          const errorMessage =
              (err as {message?: string})?.message || String(err);
          dialog.onInstallationFinished(errorMessage);
        });
  }

  override async connectedCallback() {
    super.connectedCallback();

    this.listenerIds_.push(
        this.browserProxy_.callbackRouter.onAppInstalled.addListener(
            (appInfo: IwaDevModeAppInfo) => this.onAppInstalled_(appInfo)));
    this.listenerIds_.push(
        this.browserProxy_.callbackRouter.onAppUpdated.addListener(
            (appInfo: IwaDevModeAppInfo) => this.onAppUpdated_(appInfo)));
    this.listenerIds_.push(
        this.browserProxy_.callbackRouter.onAppUninstalled.addListener(
            (appId: string) => this.onAppUninstalled_(appId)));

    if (this.devModeEnabled_) {
      const {apps} = await this.browserProxy_.handler.getInstalledAppsInfo();
      this.installedApps_ = this.sortApps_(apps);
      this.hasFetchedApps_ = true;
    }
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.listenerIds_.forEach(
        id => this.browserProxy_.callbackRouter.removeListener(id));
    this.listenerIds_ = [];
  }

  private sortApps_(apps: IwaDevModeAppInfo[]): IwaDevModeAppInfo[] {
    return apps.sort((a, b) => a.appId.localeCompare(b.appId));
  }

  private onAppInstalled_(appInfo: IwaDevModeAppInfo) {
    this.installedApps_ = this.sortApps_([...this.installedApps_, appInfo]);
  }

  private onAppUpdated_(appInfo: IwaDevModeAppInfo) {
    this.installedApps_ = this.installedApps_.map(
        app => app.appId === appInfo.appId ? appInfo : app);
  }

  private onAppUninstalled_(appId: string) {
    removeStoredUpdateOptions(appId);
    this.installedApps_ =
        this.installedApps_.filter(app => app.appId !== appId);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'iwa-dev-app': IwaDevAppElement;
  }
}

customElements.define(IwaDevAppElement.is, IwaDevAppElement);
