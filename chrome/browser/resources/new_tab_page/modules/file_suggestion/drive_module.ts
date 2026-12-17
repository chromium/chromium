// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '../info_dialog.js';
import '../module_header.js';
import './file_suggestion.js';

import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {File} from '../../file_suggestion.mojom-webui.js';
import {I18nMixinLit, loadTimeData} from '../../i18n_setup.js';
import {ModuleDescriptor} from '../module_descriptor.js';
import type {MenuItem, ModuleHeaderElement} from '../module_header.js';

import {getHtml} from './drive_module.html.js';
import {FileProxy} from './file_module_proxy.js';
import type {FileSuggestionElement} from './file_suggestion.js';

export interface DriveModuleElement {
  $: {
    fileSuggestion: FileSuggestionElement,
    moduleHeader: ModuleHeaderElement,
  };
}

const DriveModuleElementBase = I18nMixinLit(CrLitElement);

/**
 * The Drive module, which serves as an inside look to recent activity within a
 * user's Google Drive.
 */
export class DriveModuleElement extends DriveModuleElementBase {
  static get is() {
    return 'ntp-drive-module';
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      files: {type: Array},
      showInfoDialog_: {type: Boolean},
    };
  }

  accessor files: File[] = [];
  protected accessor showInfoDialog_: boolean = false;
  protected readonly showDriveModuleSeeMoreLink_: boolean =
      loadTimeData.getBoolean('showDriveModuleSeeMoreLink');
  protected readonly widgetPlatformEnabled_: boolean =
      loadTimeData.getBoolean('widgetPlatformEnabled');
  protected readonly isSignedIn_: boolean =
      loadTimeData.getBoolean('isSignedIn');

  protected getMenuItems_(): MenuItem[] {
    return [
      {
        action: 'disable',
        icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
            'modules:block' :
            'modules:block-old',
        text: this.i18n('modulesDriveDisableButtonTextV2'),
      },
      {
        action: 'info',
        icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
            'modules:info' :
            'modules:info-old',
        text: this.i18n('moduleInfoButtonTitle'),
      },
    ];
  }

  protected onDisableButtonClick_() {
    const disableEvent = new CustomEvent('disable-module', {
      bubbles: true,
      composed: true,
      detail: {
        message: loadTimeData.getStringF(
            'disableModuleToastMessage',
            loadTimeData.getString('modulesDriveSentence')),
      },
    });
    this.dispatchEvent(disableEvent);
  }

  protected onInfoButtonClick_() {
    this.showInfoDialog_ = true;
  }

  protected onInfoDialogClose_() {
    this.showInfoDialog_ = false;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-drive-module': DriveModuleElement;
  }
}

customElements.define(DriveModuleElement.is, DriveModuleElement);

async function createDriveElement(): Promise<DriveModuleElement|null> {
  const widgetPlatformEnabled =
      loadTimeData.getBoolean('widgetPlatformEnabled');
  if (widgetPlatformEnabled && !loadTimeData.getBoolean('isSignedIn')) {
    return document.createElement('ntp-drive-module');
  }
  const {files} = await FileProxy.getHandler().getFiles();
  if (files.length === 0 && !widgetPlatformEnabled) {
    return null;
  }
  const element = document.createElement('ntp-drive-module');
  element.files = files;
  return element;
}

export const driveModuleDescriptor: ModuleDescriptor = new ModuleDescriptor(
    /*id*/ 'drive', createDriveElement);
