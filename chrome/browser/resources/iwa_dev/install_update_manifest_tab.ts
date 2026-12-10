// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_input/cr_input.js';
import './combobox.js';

import type {Url} from '//resources/mojo/url/mojom/url.mojom-webui.js';

import type {ComboboxOption} from './combobox.js';
import {IwaDevInstallTabElement} from './install_tab.js';
import {getCss} from './install_update_manifest_tab.css.js';
import {getHtml} from './install_update_manifest_tab.html.js';
import type {UpdateManifest, VersionEntry} from './iwa_dev.mojom-webui.js';
import {getFilteredSortedVersions, getSortedChannelOptions} from './update_manifest_utils.js';

export interface VersionComboboxOption extends ComboboxOption {
  src: Url;
}

export const PLACEHOLDER_URL = 'https://example.com/update_manifest.json';

export const MIN_FETCH_DELAY_MS = 750;

export class IwaDevInstallUpdateManifestTabElement extends
    IwaDevInstallTabElement {
  static get is() {
    return 'iwa-dev-install-update-manifest-tab';
  }

  static override get styles() {
    return [
      super.styles,
      getCss(),
    ];
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      disabled: {type: Boolean},
      url_: {type: String, state: true},
      urlError_: {type: String, state: true},
      isFetching_: {type: Boolean, state: true},
      isManifestFetched_: {type: Boolean, state: true},
      selectedVersion_: {type: String, state: true},
      selectedChannel_: {type: String, state: true},
      versionOptions_: {type: Array, state: true},
      channelOptions_: {type: Array, state: true},
      manifestVersions_: {type: Array, state: true},
    };
  }

  accessor disabled: boolean = false;
  protected accessor url_: string = '';
  protected accessor urlError_: string = '';
  protected accessor isFetching_: boolean = false;
  protected accessor isManifestFetched_: boolean = false;
  protected accessor selectedVersion_: string = '';
  protected accessor selectedChannel_: string = '';
  protected accessor versionOptions_: VersionComboboxOption[] = [];
  protected accessor channelOptions_: ComboboxOption[] = [];
  protected accessor manifestVersions_: VersionEntry[] = [];

  private getSelectedVersionOption_(): VersionComboboxOption|undefined {
    if (!this.isManifestFetched_ || !this.selectedChannel_) {
      return undefined;
    }
    return this.versionOptions_.find(v => v.value === this.selectedVersion_);
  }

  override isValid(): boolean {
    return this.getSelectedVersionOption_() !== undefined;
  }

  override submit() {
    const versionOption = this.getSelectedVersionOption_();
    if (!versionOption) {
      return;
    }
    this.fire('request-install-from-update-manifest', {
      webBundleUrl: versionOption.src,
      updateInfo: {
        updateManifestUrl: this.url_,
        updateChannel: this.selectedChannel_,
      },
    });
  }

  private resetFetchedState_() {
    this.isManifestFetched_ = false;
    this.manifestVersions_ = [];
    this.versionOptions_ = [];
    this.channelOptions_ = [];
    this.selectedVersion_ = '';
    this.selectedChannel_ = '';
  }

  private updateVersionOptionsForChannel_() {
    this.versionOptions_ =
        getFilteredSortedVersions(this.manifestVersions_, this.selectedChannel_)
            .map((item, index) => {
              return {
                value: item.version,
                label: `${item.version}${index === 0 ? ' (Latest)' : ''}`,
                src: item.src,
              };
            });
    this.selectedVersion_ = this.versionOptions_[0]?.value || '';
  }

  private onManifestFetched_(result: {
    success?: UpdateManifest,
    error?: string,
  }) {
    this.isFetching_ = false;
    if (result.error) {
      this.urlError_ = result.error;
      this.resetFetchedState_();
    } else if (!result.success?.versions.length) {
      this.urlError_ = 'No valid version entries found in update manifest.';
      this.resetFetchedState_();
    } else if (!result.success.channels.length) {
      this.urlError_ = 'Update manifest does not define any channels.';
      this.resetFetchedState_();
    } else {
      this.manifestVersions_ = result.success.versions;
      this.channelOptions_ = getSortedChannelOptions(result.success.channels);
      this.selectedChannel_ = this.channelOptions_[0]!.value;
      this.updateVersionOptionsForChannel_();
      this.isManifestFetched_ = true;
    }
    this.notifyValidChanged();
  }

  protected async onFetchClick_() {
    this.urlError_ = '';
    if (!this.url_) {
      return;
    }
    if (!this.isValidUrl_(this.url_)) {
      this.urlError_ = 'Please enter a valid URL.';
      return;
    }

    this.isFetching_ = true;
    this.resetFetchedState_();
    this.notifyValidChanged();

    // Keep the fetching state shown for at least MIN_FETCH_DELAY_MS to give
    // visual feedback.
    const [result] = await Promise.all([
      new Promise<{success?: UpdateManifest, error?: string}>(resolve => {
        this.fire('request-parse-update-manifest-from-url', {
          url: this.url_,
          callback: resolve,
        });
      }),
      new Promise(resolve => setTimeout(resolve, MIN_FETCH_DELAY_MS)),
    ]);

    if (!this.isConnected) {
      return;
    }
    this.onManifestFetched_(result);
  }

  protected onUrlValueChanged_(e: CustomEvent<{value: string}>) {
    this.url_ = e.detail.value;
    this.urlError_ = '';
    if (this.isManifestFetched_) {
      this.resetFetchedState_();
      this.notifyValidChanged();
    }
  }

  protected onInputKeydown_(e: KeyboardEvent) {
    if (e.key === 'Enter' && !this.isFetching_ && !this.disabled) {
      e.preventDefault();
      this.onFetchClick_();
    }
  }

  protected onSelectKeydown_(e: KeyboardEvent) {
    if (e.key === 'Enter' && this.isValid() && !this.disabled) {
      this.submit();
    }
  }

  protected onVersionValueChanged_(e: CustomEvent<{value: string}>) {
    this.selectedVersion_ = e.detail.value;
    this.notifyValidChanged();
  }

  protected onChannelValueChanged_(e: CustomEvent<{value: string}>) {
    if (e.detail.value !== this.selectedChannel_) {
      this.selectedChannel_ = e.detail.value;
      this.updateVersionOptionsForChannel_();
    }
    this.notifyValidChanged();
  }

  private isValidUrl_(url: string): boolean {
    try {
      new URL(url);
      return true;
    } catch {
      return false;
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'iwa-dev-install-update-manifest-tab':
        IwaDevInstallUpdateManifestTabElement;
  }
}

customElements.define(
    IwaDevInstallUpdateManifestTabElement.is,
    IwaDevInstallUpdateManifestTabElement);
