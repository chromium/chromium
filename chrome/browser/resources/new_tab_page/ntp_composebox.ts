// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_components/composebox/composebox_aim_button.js';
import 'chrome://resources/cr_components/composebox/composebox_dropdown.js';
import 'chrome://resources/cr_components/composebox/composebox_file_inputs.js';
import 'chrome://resources/cr_components/composebox/composebox_submit.js';
import 'chrome://resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import 'chrome://resources/cr_components/composebox/composebox_input.js';
import 'chrome://resources/cr_components/composebox/error_scrim.js';
import 'chrome://resources/cr_components/composebox/file_carousel.js';
import 'chrome://resources/cr_components/composebox/composebox_tool_chip.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_components/composebox/composebox_voice_search.js';
import 'chrome://resources/cr_components/search/animated_glow.js';
import 'chrome://resources/cr_components/localized_link/localized_link.js';

import {getLoadTimeBoolean, GlifAnimationState} from 'chrome://resources/cr_components/composebox/common.js';
import type {ComposeboxFile, ComposeboxFuseboxActionRequest} from 'chrome://resources/cr_components/composebox/common.js';
import type {PageHandlerRemote} from 'chrome://resources/cr_components/composebox/composebox.mojom-webui.js';
import type {ComposeboxDropdownElement} from 'chrome://resources/cr_components/composebox/composebox_dropdown.js';
import type {ComposeboxFileInputsElement} from 'chrome://resources/cr_components/composebox/composebox_file_inputs.js';
import type {ComposeboxInputElement} from 'chrome://resources/cr_components/composebox/composebox_input.js';
import {ComposeboxEmbedderMixin} from 'chrome://resources/cr_components/composebox/composebox_mixin.js';
import type {ComposeboxEmbedderMixinInterface} from 'chrome://resources/cr_components/composebox/composebox_mixin.js';
import {ComposeboxProxyImpl} from 'chrome://resources/cr_components/composebox/composebox_proxy.js';
import type {ContextualEntrypointAndMenuElement} from 'chrome://resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import {GlowAnimationState} from 'chrome://resources/cr_components/search/constants.js';
import {EventTracker} from 'chrome://resources/js/event_tracker.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {SearchboxTutorial} from 'chrome://resources/mojo/components/omnibox/browser/fusebox_action.mojom-webui.js';
import type {PageCallbackRouter as SearchboxPageCallbackRouter, PageHandlerRemote as SearchboxPageHandlerRemote} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {UnguessableToken} from 'chrome://resources/mojo/mojo/public/mojom/base/unguessable_token.mojom-webui.js';

import {VoiceAction} from './metrics_utils.js';
import {getCss} from './ntp_composebox.css.js';
import {getHtml} from './ntp_composebox.html.js';

export interface NtpComposeboxElement extends ComposeboxEmbedderMixinInterface {
  $: {
    composeboxInput: ComposeboxInputElement,
    composebox: HTMLElement,
    matches: ComposeboxDropdownElement,
    fileInputs: ComposeboxFileInputsElement,
  };
}

export class NtpComposeboxElement extends ComposeboxEmbedderMixin
(CrLitElement) {
  static get is() {
    return 'ntp-composebox';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      entrypointName: {type: String, reflect: true},
      glifAnimationState: {
        reflect: true,
        type: String,
      },
      focused: {type: Boolean},
      /*
      `expanding_` property is used in composebox.css styles. It is added
      so that the imported styles work well. Remove this property once each
      embedder has its own styles.
      */
      expanding_: {
        reflect: true,
        type: Boolean,
      },
      shouldRemainFolded_: {
        reflect: true,
        type: Boolean,
      },
      hasContextRow_: {
        reflect: true,
        type: Boolean,
      },
      persistentAimButtonEnabled_: {
        type: Boolean,
        reflect: true,
      },
      showAimButtonExitIcon_: {type: Boolean},
    };
  }

  accessor entrypointName: string = 'Realbox';
  accessor glifAnimationState: GlifAnimationState =
      GlifAnimationState.INELIGIBLE;
  accessor focused: boolean = true;
  protected accessor expanding_: boolean = true;
  protected accessor shouldRemainFolded_: boolean = true;
  protected accessor hasContextRow_: boolean = false;
  protected accessor persistentAimButtonEnabled_: boolean =
      getLoadTimeBoolean('composeboxPersistentAimButton', false);
  protected accessor showAimButtonExitIcon_: boolean =
      getLoadTimeBoolean('composeboxPersistentAimButtonWithX', false);

  private readonly searchboxCallbackRouter_: SearchboxPageCallbackRouter;
  private readonly pageHandler_: PageHandlerRemote;
  private readonly searchboxHandler_: SearchboxPageHandlerRemote;
  private readonly eventTracker_: EventTracker = new EventTracker();
  private readonly outsideClickEnabled_: boolean =
      getLoadTimeBoolean('composeboxRealboxOutsideClick', false);

  constructor() {
    super();
    this.pageHandler_ = ComposeboxProxyImpl.getInstance().handler;
    this.searchboxCallbackRouter_ =
        ComposeboxProxyImpl.getInstance().searchboxCallbackRouter;
    this.searchboxHandler_ = ComposeboxProxyImpl.getInstance().searchboxHandler;
  }

  override connectedCallback() {
    super.connectedCallback();
    this.animationState = GlowAnimationState.EXPANDING;
    this.focusInput();
    this.refreshTabSuggestions(/*forceRefresh=*/ true);
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.eventTracker_.removeAll();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (this.outsideClickEnabled_ && changedProperties.has('focused')) {
      if (this.hasUpdated && changedProperties.get('focused') === true &&
          !this.focused && !this.submitting) {
        this.clearAutocompleteMatches();
      } else {
        this.showDropdown = this.computeShowDropdown();
      }
    }
    this.shouldRemainFolded_ = this.computeShouldRemainFolded_();
    this.hasContextRow_ = this.computeHasContextRow_();
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (this.outsideClickEnabled_ &&
        changedProperties.get('focused') === false && this.focused &&
        !this.submitting && (this.showZps || this.input)) {
      this.queryAutocomplete(/* clearMatches= */ false);
    }
  }

  override get keepMenuOpenOnTabSelect(): boolean {
    return getLoadTimeBoolean('keepMenuOpenOnTabSelectForRealbox', false);
  }

  override getPageHandler(): PageHandlerRemote {
    return this.pageHandler_;
  }

  override getSearchboxHandler(): SearchboxPageHandlerRemote {
    return this.searchboxHandler_;
  }

  override getSearchboxCallbackRouter(): SearchboxPageCallbackRouter {
    return this.searchboxCallbackRouter_;
  }

  override getActiveElement(): Element|null {
    return this.shadowRoot?.activeElement || null;
  }

  override getInputElement(): ComposeboxInputElement {
    return this.$.composeboxInput;
  }

  override getDropdownElement(): ComposeboxDropdownElement {
    return this.$.matches;
  }

  override getContextEntrypointElement(): ContextualEntrypointAndMenuElement|
      null {
    return this.shadowRoot?.querySelector<ContextualEntrypointAndMenuElement>(
               '#contextEntrypoint') ||
        null;
  }

  override getFileInputsElement(): ComposeboxFileInputsElement|null {
    return this.shouldDisableFileInputs() ? null : this.$.fileInputs;
  }

  private computeShouldRemainFolded_(): boolean {
    if (this.errorMessage) {
      return false;
    }
    if (this.hasFiles()) {
      return false;
    }
    if (this.inToolMode) {
      return false;
    }
    if (this.outsideClickEnabled_) {
      if (this.input) {
        return false;
      }
      if ((this.result?.matches?.length ?? 0) > 0 && this.focused) {
        return false;
      }
    } else if ((this.result?.matches?.length ?? 0) > 0) {
      return false;
    }
    if (this.hasTabs()) {
      return false;
    }
    return true;
  }

  private computeHasContextRow_(): boolean {
    return this.showFileCarousel || this.inToolMode || this.hasTabs();
  }

  override shouldShowDivider(): boolean {
    if (this.persistentAimButtonEnabled_ && !this.hasContextRow_) {
      return false;
    }
    if (this.hasTabs() && !this.hasNonTabFiles()) {
      return this.showDropdown;
    }
    return super.shouldShowDivider();
  }

  override shouldHandleSuggestionFuseboxActions(): boolean {
    return true;
  }

  override shouldWaitForDelayedTabContext(): boolean {
    return true;
  }

  override onVoiceSearchStarted() {
    this.fire('voice-search-action', {value: VoiceAction.ACTIVATE});
  }

  override onVoiceSearchQuerySubmitted() {
    this.fire('voice-search-action', {value: VoiceAction.QUERY_SUBMITTED});
  }

  override deleteFile(uuidToDelete: UnguessableToken, fromUserAction?: boolean):
      ComposeboxFile|null {
    const file = super.deleteFile(uuidToDelete, fromUserAction);
    if (file) {
      this.queryAutocomplete(/* clearMatches= */ true);
    }
    return file;
  }

  override async handleFuseboxAction(request: ComposeboxFuseboxActionRequest) {
    if (this.energyEffectAnimationEnabled &&
        request.fuseboxAction?.searchboxTutorial ===
            SearchboxTutorial.kGlowPlusButton) {
      this.glifAnimationState = GlifAnimationState.INELIGIBLE;
      requestAnimationFrame(() => {
        this.glifAnimationState = GlifAnimationState.STARTED;
      });
    }
    await super.handleFuseboxAction(request);
  }

  override computeShowDropdown(): boolean {
    if (this.outsideClickEnabled_ && !this.focused) {
      return false;
    }
    return super.computeShowDropdown();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-composebox': NtpComposeboxElement;
  }
}

customElements.define(NtpComposeboxElement.is, NtpComposeboxElement);
