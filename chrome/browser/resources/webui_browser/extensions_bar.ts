// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import './extension.js';

import type {CrIconButtonElement} from '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import {assert} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {TrackedElementManager} from '//resources/js/tracked_element/tracked_element_manager.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import type {MenuSourceType} from '//resources/mojo/ui/base/mojom/menu_source_type.mojom-webui.js';
import {getExtensionActionKey} from '/shared/extension_action_id.js';
import {PageCallbackRouter, PageHandlerFactory, PageHandlerRemote} from '/shared/extensions_bar.mojom-webui.js';
import type {ExtensionActionId, ExtensionActionInfo} from '/shared/extensions_bar_data_model.mojom-webui.js';
import type {IconUpdate} from '/shared/icon_handle.mojom-webui.js';
import {IconTable} from '/shared/icon_table.js';
import {HighlightTracker} from '/shared/toolbar_button.js';

import type {ExtensionElement} from './extension.js';
import {getCss} from './extensions_bar.css.js';

export class ExtensionsBarElement extends CrLitElement {
  static get is() {
    return 'webui-browser-extensions-bar';
  }

  static override get styles() {
    return getCss();
  }

  // We manage the rendering directly.
  override render() {
    return '';
  }

  static override get properties() {
    return {
      visible: {type: Boolean, reflect: true},
    };
  }

  accessor visible: boolean = false;

  private callbackRouter: PageCallbackRouter = new PageCallbackRouter();
  private handler: PageHandlerRemote = new PageHandlerRemote();

  private buttons: Map<string, ExtensionElement> = new Map();
  private iconTable_: IconTable = IconTable.getInstance();
  private extensionsMenuButton: CrIconButtonElement;
  private trackedElementManager: TrackedElementManager;
  // Tracks whether a bubble is anchored to the extensions menu button.
  private menuButtonHighlightTracker_: HighlightTracker =
      new HighlightTracker();

  constructor() {
    super();
    this.trackedElementManager = TrackedElementManager.getInstance();
    this.extensionsMenuButton = document.createElement('cr-icon-button');
    this.extensionsMenuButton.id = 'extensionsMenuButton';
    this.extensionsMenuButton.ironIcon = 'webui-browser:chrome-extension';
    this.extensionsMenuButton.title =
        loadTimeData.getString('tooltipExtensionsButton');
    this.extensionsMenuButton.addEventListener(
        'pointerdown', this.menuButtonHighlightTracker_.onPointerdown);
    this.extensionsMenuButton.addEventListener(
        'click', this.extensionMenuButtonClicked.bind(this));
    this.trackedElementManager.startTracking(
        this.extensionsMenuButton, 'kExtensionsMenuButtonElementId', {
          secondaryId: 'ext:',
          onHighlightChanged:
              this.menuButtonHighlightTracker_.onHighlightChanged,
        });

    const factory = PageHandlerFactory.getRemote();
    factory.createPageHandler(
        this.callbackRouter.$.bindNewPipeAndPassRemote(),
        this.handler.$.bindNewPipeAndPassReceiver());
    this.callbackRouter.actionsAddedOrUpdated.addListener(
        this.actionsAddedOrUpdated.bind(this));
    this.callbackRouter.actionRemoved.addListener(
        this.actionRemoved.bind(this));
    this.callbackRouter.actionPoppedOut.addListener(
        this.actionPoppedOut.bind(this));
  }

  protected override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.shadowRoot.appendChild(this.extensionsMenuButton);
  }


  private actionsAddedOrUpdated(
      icons: IconUpdate[], updates: ExtensionActionInfo[]) {
    this.iconTable_.applyUpdates(icons);
    for (const update of updates) {
      const key = getExtensionActionKey(update.id);
      if (!this.buttons.has(key)) {
        const extensionButton =
            document.createElement('webui-browser-extension');
        extensionButton.init(key, this);
        this.buttons.set(key, extensionButton);
        this.shadowRoot.insertBefore(
            extensionButton, this.extensionsMenuButton);
      }

      const extensionButton = this.buttons.get(key);
      assert(extensionButton);
      // The ID may change even if the key doesn't, e.g. the request access
      // button's sequence number.
      extensionButton.actionId = update.id;
      extensionButton.iconHandle = update.icon;
      extensionButton.setAttribute('aria-label', update.accessibleName);
      extensionButton.setAttribute('title', update.tooltip);
      extensionButton.visible = update.isVisible;
      extensionButton.text = update.text;

      extensionButton.requestUpdate();
    }
    this.updateVisibility();
  }

  private actionRemoved(icons: IconUpdate[], actionId: string) {
    this.iconTable_.applyUpdates(icons);
    const extensionButton = this.buttons.get(actionId);
    assert(extensionButton);
    this.buttons.delete(actionId);
    extensionButton.remove();
    this.updateVisibility();
  }

  private actionPoppedOut() {
    // TODO(webium): If we have an animation (which we ought to); this should
    // probably consider its timing.
    return {};
  }

  private updateVisibility() {
    this.visible = (this.buttons.size !== 0);
  }

  onClick(id: ExtensionActionId) {
    this.handler.executeUserAction(id);
  }

  onContextMenu(source: MenuSourceType, id: ExtensionActionId) {
    this.handler.showContextMenu(source, id);
  }

  private extensionMenuButtonClicked(e: PointerEvent) {
    if (this.menuButtonHighlightTracker_.shouldSkipClick(e)) {
      return;
    }
    this.handler.toggleExtensionsMenuFromWebUI();
  }

  /* Still TODO things:
   * Context menus.
   * Disabled icons.
   */
}

declare global {
  interface HTMLElementTagNameMap {
    'webui-browser-extensions-bar': ExtensionsBarElement;
  }
}

customElements.define(ExtensionsBarElement.is, ExtensionsBarElement);
