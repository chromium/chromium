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
      inFlightAppActions_: {type: Object, state: true},
      toastMessage_: {type: String, state: true},
      toastActionAppId_: {type: String, state: true},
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
  protected accessor toastActionAppId_: string|null = null;
  protected accessor inFlightAppActions_: Map<string, 'updating'|'applying'> =
      new Map();
  protected accessor selectedAppForUpdateOptions_: IwaDevModeAppInfo|null =
      null;
  private browserProxy_: BrowserProxy = browserProxyFactory.getInstance();
  private listenerIds_: number[] = [];
  private applyFailedDuringUpdateAppIds_: Set<string> = new Set();

  protected async onRequestUpdate_(e: CustomEvent<{app: IwaDevModeAppInfo}>) {
    const app = e.detail.app;
    if (this.inFlightAppActions_.has(app.appId)) {
      return;
    }
    this.dismissStaleToastActionForApp_(app.appId);
    this.applyFailedDuringUpdateAppIds_.delete(app.appId);
    this.setInFlightAppAction_(app.appId, 'updating');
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

      const applyFailedDuringUpdate =
          this.applyFailedDuringUpdateAppIds_.delete(app.appId);
      if ('error' in outcome) {
        this.showToast_(outcome.error, /*isError=*/ true);
        return;
      }
      this.showUpdateResultToast_(app, outcome.result, applyFailedDuringUpdate);
    } finally {
      this.applyFailedDuringUpdateAppIds_.delete(app.appId);
      this.clearInFlightAppAction_(app.appId, 'updating');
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
      Promise<{result: UpdateResult}|{error: string}|null> {
    const updatePromise = this.triggerAppUpdate_(app);
    try {
      return {result: await updatePromise};
    } catch (err: unknown) {
      if (app.source.bundlePath &&
          (err as {code?: Code})?.code === Code.kCancelled) {
        return null;
      }
      const errorMsg = (err as {message?: string})?.message || String(err);
      return {error: `Update failed for ${app.name}: ${errorMsg}`};
    }
  }

  private showUpdateResultToast_(
      app: IwaDevModeAppInfo, result: UpdateResult,
      applyFailedDuringUpdate: boolean) {
    const tag = whichUpdateResult(result);
    switch (tag) {
      case UpdateResultFieldTags.UPDATED_VERSION:
        this.showToast_(`Updated ${app.name} to v${result.updatedVersion!}.`);
        return;
      case UpdateResultFieldTags.NO_UPDATE_FOUND:
        this.showToast_('App is already up to date.');
        return;
      case UpdateResultFieldTags.PENDING_UPDATE_VERSION: {
        const currentApp =
            this.installedApps_.find(item => item.appId === app.appId);
        if (!currentApp || applyFailedDuringUpdate) {
          return;
        }
        const pendingVersion = result.pendingUpdateVersion!;
        if (!currentApp.pendingUpdateVersion &&
            currentApp.installedVersion === pendingVersion) {
          this.showToast_(
              `Updated ${currentApp.name} to v${currentApp.installedVersion}.`);
          return;
        }
        this.showToast_(
            `Update for ${currentApp.name} to v${pendingVersion} ready. ` +
                'Close app windows to apply.',
            /*isError=*/ false, ERROR_TOAST_DURATION_MS, app.appId);
        return;
      }
      default:
        assertNotReachedCase(tag);
    }
  }

  protected onCloseToastClick_() {
    this.toastActionAppId_ = null;
    this.shadowRoot.querySelector<CrToastElement>('#toast')!.hide();
  }

  protected onToastActionClick_() {
    const appId = this.toastActionAppId_;
    this.toastActionAppId_ = null;
    this.shadowRoot.querySelector<CrToastElement>('#toast')!.hide();
    if (appId) {
      void this.applyPendingUpdate_(appId);
    }
  }

  private dismissStaleToastActionForApp_(appId: string) {
    if (this.toastActionAppId_ !== appId) {
      return;
    }
    this.toastActionAppId_ = null;
    this.shadowRoot.querySelector<CrToastElement>('#toast')!.hide();
  }

  private showToast_(
      message: string, isError: boolean = false, durationMs?: number,
      actionAppId: string|null = null) {
    this.toastMessage_ = message;
    this.toastActionAppId_ = actionAppId;
    const toast = this.shadowRoot.querySelector<CrToastElement>('#toast')!;
    toast.duration =
        durationMs ?? (isError ? ERROR_TOAST_DURATION_MS : TOAST_DURATION_MS);
    toast.show();
  }

  protected async onApplyPendingUpdate_(e: CustomEvent<{appId: string}>) {
    await this.applyPendingUpdate_(e.detail.appId);
  }

  private async applyPendingUpdate_(appId: string) {
    if (this.inFlightAppActions_.has(appId)) {
      return;
    }
    this.dismissStaleToastActionForApp_(appId);
    this.setInFlightAppAction_(appId, 'applying');
    try {
      await this.browserProxy_.handler.applyPendingUpdate(appId);
    } catch (err: unknown) {
      this.clearInFlightAppAction_(appId, 'applying');
      if ((err as {code?: Code})?.code === Code.kAborted) {
        return;
      }
      const app = this.installedApps_.find(item => item.appId === appId);
      if (app) {
        const errorMessage =
            (err as {message?: string})?.message || String(err);
        this.showToast_(
            `Update failed for ${app.name}: ${errorMessage}`,
            /*isError=*/ true);
      }
    }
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
    this.listenerIds_.push(
        this.browserProxy_.callbackRouter.onUpdateApplyFailed.addListener(
            (appId: string, errorMessage: string) => {
              this.onUpdateApplyFailed_(appId, errorMessage);
            }));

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
    const prevApp =
        this.installedApps_.find(app => app.appId === appInfo.appId);
    if (!appInfo.pendingUpdateVersion) {
      this.clearInFlightAppAction_(appInfo.appId, 'applying');
    }
    this.installedApps_ = this.installedApps_.map(
        app => app.appId === appInfo.appId ? appInfo : app);

    if (appInfo.pendingUpdateVersion) {
      return;
    }

    const isUpdating =
        this.inFlightAppActions_.get(appInfo.appId) === 'updating';
    if (prevApp?.pendingUpdateVersion &&
        appInfo.installedVersion !== prevApp.installedVersion && !isUpdating) {
      this.showToast_(
          `Updated ${appInfo.name} to v${appInfo.installedVersion}.`);
      return;
    }

    this.dismissStaleToastActionForApp_(appInfo.appId);
  }

  private onAppUninstalled_(appId: string) {
    this.clearInFlightAppAction_(appId, 'applying');
    this.dismissStaleToastActionForApp_(appId);
    this.applyFailedDuringUpdateAppIds_.delete(appId);
    removeStoredUpdateOptions(appId);
    this.installedApps_ =
        this.installedApps_.filter(app => app.appId !== appId);
  }

  private onUpdateApplyFailed_(appId: string, errorMessage: string) {
    this.clearInFlightAppAction_(appId, 'applying');
    if (this.inFlightAppActions_.get(appId) === 'updating') {
      this.applyFailedDuringUpdateAppIds_.add(appId);
    }
    const app = this.installedApps_.find(item => item.appId === appId);
    if (app) {
      this.showToast_(
          `Update failed for ${app.name}: ${errorMessage}`, /*isError=*/ true);
    } else {
      this.dismissStaleToastActionForApp_(appId);
    }
  }

  private setInFlightAppAction_(appId: string, action: 'updating'|'applying') {
    if (this.inFlightAppActions_.get(appId) === action) {
      return;
    }
    const next = new Map(this.inFlightAppActions_);
    next.set(appId, action);
    this.inFlightAppActions_ = next;
  }

  private clearInFlightAppAction_(
      appId: string, action?: 'updating'|'applying') {
    const current = this.inFlightAppActions_.get(appId);
    if (!current || (action !== undefined && current !== action)) {
      return;
    }
    const next = new Map(this.inFlightAppActions_);
    next.delete(appId);
    this.inFlightAppActions_ = next;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'iwa-dev-app': IwaDevAppElement;
  }
}

customElements.define(IwaDevAppElement.is, IwaDevAppElement);
