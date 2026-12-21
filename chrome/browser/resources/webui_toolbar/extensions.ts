// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './extension.js';
import './toolbar_divider.js';

import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import {getExtensionActionKey, isExtensionAction} from '/shared/extension_action_id.js';
import type {ExtensionActionInfo} from '/shared/extensions_bar_data_model.mojom-webui.js';

import {BrowserProxyImpl} from './browser_proxy.js';
import {getHtml} from './extensions.html.js';
import {OverflowableToolbarActionContainerMixin} from './overflowable_toolbar_action_container_mixin.js';
import type {OverflowableToolbarActionElement} from './overflowable_toolbar_action_mixin.js';
import {getCss} from './toolbar_action_container.css.js';
import {ToolbarActionContainerMixin} from './toolbar_action_container_mixin.js';

const initialState: ExtensionActionInfo[] = [];

const ExtensionsElementBase = OverflowableToolbarActionContainerMixin(
    ToolbarActionContainerMixin(CrLitElement, initialState));

export class ExtensionsElement extends ExtensionsElementBase {
  static get is() {
    return 'webui-toolbar-extensions';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  // Whether the browser's initial state has been rendered. Until then, all
  // updates are treated as initial.
  private initialStateRendered_: boolean = false;

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.initialStateRendered_ = false;
  }

  // Called once the browser's initial state has been rendered.
  markInitialStateRendered() {
    this.initialStateRendered_ = true;
  }

  // ToolbarActionContainerMixin override
  override isInitialUpdate(_newStates: ExtensionActionInfo[]): boolean {
    return !this.initialStateRendered_;
  }

  // ToolbarActionContainerMixin override
  override getKey(state: ExtensionActionInfo): string {
    return getExtensionActionKey(state.id);
  }

  // OverflowableToolbarActionContainerMixin override. Selects the extension
  // actions and the divider by tag name, since they may not be the only
  // children: TrackedElementManager adds an element after an action while a
  // dialog is anchored to it.
  override getActions(): OverflowableToolbarActionElement[] {
    return Array.from(
        this.shadowRoot.querySelectorAll<OverflowableToolbarActionElement>(
            `${this.childTagName}, toolbar-divider`));
  }

  override moveItem(id: string, index: number) {
    BrowserProxyImpl.getInstance().toolbarUIHandler.moveExtensionAction(
        id, index);
  }

  override moveItemBy(id: string, delta: number) {
    BrowserProxyImpl.getInstance().toolbarUIHandler.moveExtensionActionBy(
        id, delta);
  }

  override getMimeType() {
    return 'application/x-webui-extension-action';
  }

  override getBroadcastChannelName() {
    return 'extension-action-drag';
  }

  override get childTagName() {
    return 'webui-toolbar-extension';
  }

  override isDraggable(state: ExtensionActionInfo, _index: number): boolean {
    return this.isExtensionAction(state) && state.reorderable;
  }

  // Returns whether `state` is for an actual extension, as opposed to the
  // extensions menu button or the request access button.
  isExtensionAction(state: ExtensionActionInfo): boolean {
    return isExtensionAction(state.id);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'webui-toolbar-extensions': ExtensionsElement;
  }
}

customElements.define(ExtensionsElement.is, ExtensionsElement);
