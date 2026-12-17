// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_components/composebox/composebox_dropdown.js';
import '//resources/cr_components/composebox/composebox_file_inputs.js';
import '//resources/cr_components/composebox/composebox_input.js';
import '//resources/cr_components/composebox/composebox_tool_chip.js';
import '//resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import '//resources/cr_components/composebox/contextual_entrypoint_button.js';
import '//resources/cr_components/composebox/composebox_submit.js';
import '//resources/cr_components/composebox/error_scrim.js';
import '//resources/cr_components/composebox/file_carousel.js';
import '//resources/cr_components/search/animated_glow.js';
import '//resources/cr_elements/cr_action_menu/cr_action_menu.js';

import type {ComposeboxFile} from '//resources/cr_components/composebox/common.js';
import {getLoadTimeBoolean, SubmitButtonIconType} from '//resources/cr_components/composebox/common.js';
import type {PageHandlerRemote} from '//resources/cr_components/composebox/composebox.mojom-webui.js';
import type {ComposeboxDropdownElement} from '//resources/cr_components/composebox/composebox_dropdown.js';
import type {ComposeboxFileInputsElement} from '//resources/cr_components/composebox/composebox_file_inputs.js';
import type {ComposeboxInputElement} from '//resources/cr_components/composebox/composebox_input.js';
import {ComposeboxEmbedderMixin} from '//resources/cr_components/composebox/composebox_mixin.js';
import {ComposeboxProxyImpl} from '//resources/cr_components/composebox/composebox_proxy.js';
import type {ContextualEntrypointAndMenuElement} from '//resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import type {ContextualEntrypointButtonElement} from '//resources/cr_components/composebox/contextual_entrypoint_button.js';
import {HelpBubbleMixinLit} from '//resources/cr_components/help_bubble/help_bubble_mixin_lit.js';
import {GlowAnimationState} from '//resources/cr_components/search/constants.js';
import {AnchorAlignment} from '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrActionMenuElement} from '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import type {AutocompleteResult, PageCallbackRouter as SearchboxPageCallbackRouter, PageHandlerRemote as SearchboxPageHandlerRemote, SelectedFileInfo} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {ContextUploadErrorType} from '//resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import {ContextUploadStatus, InputType, ToolMode} from '//resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import type {UnguessableToken} from '//resources/mojo/mojo/public/mojom/base/unguessable_token.mojom-webui.js';

import {getCss} from './composebox.css.js';
import {getHtml} from './composebox.html.js';
import {browserProxyFactory} from './omnibox_everywhere.mojom-webui.js';
import {installContextMenuToggleCloseListeners, PostMenuHoverSuppressor} from './unbounded_menu_utils.js';

export interface OmniboxEverywhereComposeboxElement {
  $: {
    composeboxInput: ComposeboxInputElement,
    composebox: HTMLElement,
    matches: ComposeboxDropdownElement,
    fileInputs: ComposeboxFileInputsElement,
  };
}

const OmniboxEverywhereComposeboxElementBase =
    HelpBubbleMixinLit(ComposeboxEmbedderMixin(CrLitElement));

export class OmniboxEverywhereComposeboxElement extends
    OmniboxEverywhereComposeboxElementBase {
  static get is() {
    return 'omnibox-everywhere-composebox';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      applyContextButtonBackground: {
        reflect: true,
        type: Boolean,
      },
      entrypointName: {type: String, reflect: true},
      disableComposeboxAnimation: {type: Boolean},
      energyEffectAnimationEnabled: {type: Boolean},
      submitButtonIconType: {type: String},
      clearAllInputsWhenSubmittingQuery: {type: Boolean},
      isScreenshotMenuOpen: {
        type: Boolean,
        reflect: true,
        attribute: 'is-screenshot-menu-open',
      },
      isContextMenuOpen: {
        type: Boolean,
        reflect: true,
        attribute: 'is-context-menu-open',
      },
      isPendingContextUpload: {
        type: Boolean,
      },
      isActive: {
        type: Boolean,
        reflect: true,
        attribute: 'is-active',
      },
      isLensHelpBubbleShowing: {type: Boolean},
      omniboxEverywhereUnboundedEnabled: {type: Boolean},
    };
  }

  accessor isActive: boolean = true;
  accessor isPendingContextUpload: boolean = false;
  accessor isLensHelpBubbleShowing: boolean = false;
  accessor omniboxEverywhereUnboundedEnabled: boolean =
      getLoadTimeBoolean('omniboxEverywhereUnboundedEnabled', false);

  /**
   * Entrypoint name used by SearchAnimatedGlowElement and
   * ComposeboxEmbedderMixin to apply embedder-specific styling and themes.
   */
  accessor entrypointName: string = 'OmniboxEverywhere';
  accessor disableComposeboxAnimation: boolean = false;
  accessor applyContextButtonBackground: boolean = false;
  accessor isScreenshotMenuOpen: boolean = false;
  accessor isContextMenuOpen: boolean = false;
  override accessor energyEffectAnimationEnabled: boolean =
      getLoadTimeBoolean('composeboxEnergyEffectAnimationEnabled', true);
  override accessor submitButtonIconType = SubmitButtonIconType.FORWARD;
  // Because Omnibox Everywhere keeps its WebContents alive in the background
  // across hide/show cycles, clear all inputs and attachments upon query
  // submission so subsequent invocations start fresh.
  override accessor clearAllInputsWhenSubmittingQuery: boolean = true;

  override onVoiceSearchButtonClick() {
    this.dispatchEvent(
        new Event('open-voice-search', {bubbles: true, composed: true}));
  }

  // Report text input focus to the app. A `focusin` moving between two
  // controls inside this shadow tree is not dispatched past it.
  override onInputFocusin() {
    super.onInputFocusin();
    this.fire('text-input-focused');
  }

  private wasScreenshotMenuOpenOnPointerDown_: boolean = false;
  private screenshotPointerupAbortController_: AbortController|null = null;
  private screenshotPointerupTimeoutId_: number|null = null;

  private clearScreenshotPointerupListener_() {
    this.screenshotPointerupAbortController_?.abort();
    this.screenshotPointerupAbortController_ = null;
    if (this.screenshotPointerupTimeoutId_ !== null) {
      clearTimeout(this.screenshotPointerupTimeoutId_);
      this.screenshotPointerupTimeoutId_ = null;
    }
  }

  protected onLensSearchPointerdown_(e: PointerEvent) {
    if (e.button !== 0) {
      return;
    }
    this.clearScreenshotPointerupListener_();
    this.wasScreenshotMenuOpenOnPointerDown_ = this.isScreenshotMenuOpen;
    if (this.wasScreenshotMenuOpenOnPointerDown_) {
      this.screenshotPointerupAbortController_ = new AbortController();
      window.addEventListener('pointerup', () => {
        this.screenshotPointerupTimeoutId_ = setTimeout(() => {
          this.screenshotPointerupTimeoutId_ = null;
          this.wasScreenshotMenuOpenOnPointerDown_ = false;
        }, 0);
      }, {once: true, signal: this.screenshotPointerupAbortController_.signal});
    }
  }

  protected onLensSearchPointercancel_() {
    this.clearScreenshotPointerupListener_();
    this.wasScreenshotMenuOpenOnPointerDown_ = false;
  }

  protected async onLensSearchClick_(e: Event) {
    this.clearScreenshotPointerupListener_();
    const wasOpen =
        this.wasScreenshotMenuOpenOnPointerDown_ || this.isScreenshotMenuOpen;
    this.wasScreenshotMenuOpenOnPointerDown_ = false;
    if (wasOpen) {
      if (this.omniboxEverywhereUnboundedEnabled) {
        this.getScreenshotMenu_()?.close();
      }
      this.isScreenshotMenuOpen = false;
      this.showDropdown = this.computeShowDropdown();
      return;
    }
    this.notifyHelpBubbleAnchorActivated(
        'kOmniboxEverywhereLensButtonElementId');
    this.hideHelpBubble('kOmniboxEverywhereLensButtonElementId');
    const anchor = e.currentTarget as HTMLElement;
    if (this.omniboxEverywhereUnboundedEnabled) {
      this.closeContextMenu_();
      const menu = this.getScreenshotMenu_();
      if (!menu) {
        return;
      }
      this.isScreenshotMenuOpen = true;
      this.showDropdown = this.computeShowDropdown();
      const isUnbounded = await menu.setUnbounded();
      await this.updateComplete;
      if (!this.isConnected || !anchor.isConnected ||
          !this.omniboxEverywhereUnboundedEnabled ||
          !this.isScreenshotMenuOpen || menu.open) {
        return;
      }
      if (isUnbounded) {
        browserProxyFactory.getInstance().handler.onLensSearchClicked();
        menu.showAt(anchor, {
          anchorAlignmentX: AnchorAlignment.AFTER_START,
          anchorAlignmentY: AnchorAlignment.AFTER_END,
          noOffset: true,
        });
        return;
      }
    }
    this.isScreenshotMenuOpen = true;
    const rect = anchor.getBoundingClientRect();
    this.searchboxHandler_.showScreenshotMenu({
      x: Math.round(rect.left),
      y: Math.round(rect.top),
      width: Math.round(rect.width),
      height: Math.round(rect.height),
    });
  }

  override onContextMenuEntrypointClick(e?: CustomEvent<{
    anchorRect?: {x: number, y: number, width: number, height: number},
  }>) {
    // Update host state (`isContextMenuOpen` and `showDropdown`) synchronously
    // on click before `ContextualEntrypointAndMenuElement` promotes the inner
    // `<dialog unbounded>` into a live `UnboundedElement`, avoiding descendant
    // style invalidations on the active unbounded subtree.
    this.isContextMenuOpen = true;
    this.showDropdown = this.computeShowDropdown();
    if (this.omniboxEverywhereUnboundedEnabled) {
      this.closeScreenshotMenu_();
      return;
    }
    const rect = e?.detail?.anchorRect ||
        this.getContextEntrypointElement()?.getBoundingClientRect();
    if (rect) {
      browserProxyFactory.getInstance().handler.showContextActionMenu({
        x: Math.round(rect.x),
        y: Math.round(rect.y),
        width: Math.round(rect.width),
        height: Math.round(rect.height),
      });
    }
  }

  private prepareForContextUpload_() {
    this.hoverSuppressor_.activate();
    this.closeContextMenu_();
    this.closeScreenshotMenu_();
    this.isPendingContextUpload = true;
    this.showDropdown = false;
  }

  protected onScreenshotMenuClose_() {
    if (this.omniboxEverywhereUnboundedEnabled && this.isScreenshotMenuOpen) {
      this.hoverSuppressor_.activate();
    }
    this.isScreenshotMenuOpen = false;
    this.showDropdown = this.computeShowDropdown();
  }

  protected onScreenshotEntireScreenClick_() {
    if (this.omniboxEverywhereUnboundedEnabled) {
      this.prepareForContextUpload_();
    } else {
      this.getScreenshotMenu_()?.close();
    }
    this.searchboxHandler_.startScreenshare(/*preferEntireScreen=*/ true);
  }

  protected onScreenshotWindowClick_() {
    if (this.omniboxEverywhereUnboundedEnabled) {
      this.prepareForContextUpload_();
    } else {
      this.getScreenshotMenu_()?.close();
    }
    this.searchboxHandler_.startScreenshare(/*preferEntireScreen=*/ false);
  }

  protected onScreenshotRegionClick_() {
    if (this.omniboxEverywhereUnboundedEnabled) {
      this.prepareForContextUpload_();
    } else {
      this.getScreenshotMenu_()?.close();
    }
    this.searchboxHandler_.captureRegionScreenshot();
  }

  protected isScreenshotCommandEnabled_(): boolean {
    if (this.inputState?.disabledInputTypes.includes(InputType.kLensImage)) {
      return false;
    }
    if (this.inputState && this.inputState.maxTotalInputs > 0) {
      return this.attachedContext.size < this.inputState.maxTotalInputs;
    }
    return this.attachedContext.size < this.maxFileCount;
  }

  private getScreenshotMenu_(): CrActionMenuElement|null {
    return this.shadowRoot?.querySelector<CrActionMenuElement>(
               '#screenshotMenu') ||
        null;
  }
  private webuiOmniboxSimplificationEnabled_: boolean =
      getLoadTimeBoolean('webuiOmniboxSimplificationEnabled', false);
  private pageHandler_: PageHandlerRemote;
  private searchboxCallbackRouter_: SearchboxPageCallbackRouter;
  private searchboxHandler_: SearchboxPageHandlerRemote;
  private glowAnimationRafId_: number|null = null;
  private glowAnimationTimeoutId_: number|null = null;
  private closeContextMenu_() {
    (this.getContextEntrypointElement() as ContextualEntrypointAndMenuElement |
     null)
        ?.closeMenu?.();
    this.isContextMenuOpen = false;
  }

  private closeScreenshotMenu_() {
    this.getScreenshotMenu_()?.close(!this.isConnected);
    this.isScreenshotMenuOpen = false;
  }

  // Close menus and collapse the dropdown immediately;
  // `OmniboxEverywhereFileSelector` defers presenting the native picker until
  // Blink finishes tearing down the unbounded popup window
  // (`DidPresentFrameAfterDismissal()`).
  override onOpenImageUpload(e?: Event) {
    super.onOpenImageUpload(e);
    if (this.omniboxEverywhereUnboundedEnabled) {
      e?.stopPropagation();
      this.prepareForContextUpload_();
      browserProxyFactory.getInstance().handler.openFileUploadDialog(
          /*isImage=*/ true);
    }
  }

  override onOpenFileUpload(e?: Event) {
    super.onOpenFileUpload(e);
    if (this.omniboxEverywhereUnboundedEnabled) {
      e?.stopPropagation();
      this.prepareForContextUpload_();
      browserProxyFactory.getInstance().handler.openFileUploadDialog(
          /*isImage=*/ false);
    }
  }

  override async onOpenDriveUpload() {
    if (this.omniboxEverywhereUnboundedEnabled) {
      this.closeContextMenu_();
    }
    await super.onOpenDriveUpload();
  }

  private onVisibilityChange_ = () => {
    if (document.hidden && this.omniboxEverywhereUnboundedEnabled) {
      this.closeContextMenu_();
      this.closeScreenshotMenu_();
      this.showDropdown = this.computeShowDropdown();
    }
  };
  private hoverSuppressor_ = new PostMenuHoverSuppressor(this);

  constructor() {
    super();
    this.pageHandler_ = ComposeboxProxyImpl.getInstance().handler;
    this.searchboxCallbackRouter_ =
        ComposeboxProxyImpl.getInstance().searchboxCallbackRouter;
    this.searchboxHandler_ = ComposeboxProxyImpl.getInstance().searchboxHandler;
  }

  override connectedCallback() {
    super.connectedCallback();
    document.addEventListener('visibilitychange', this.onVisibilityChange_);
    if (!this.isPendingContextUpload) {
      this.playGlowAnimation();
      this.refreshTabSuggestions(/*forceRefresh=*/ true);
      // Because Omnibox Everywhere sets `searchbox-next-enabled`, the mixin's
      // default `queryZpsOnLoad` in connectedCallback is bypassed. Explicitly
      // query autocomplete here to populate zero-prefix suggestions when
      // opening or re-opening Composebox with an empty query.
      this.queryAutocomplete(/* clearMatches= */ true);
    }
    this.searchboxListenerIds.push(
        this.getSearchboxCallbackRouter().onScreenshotMenuClosed.addListener(
            () => {
              this.isScreenshotMenuOpen = false;
            }));
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.clearScreenshotPointerupListener_();
    document.removeEventListener('visibilitychange', this.onVisibilityChange_);
    if (this.omniboxEverywhereUnboundedEnabled) {
      this.closeContextMenu_();
      this.closeScreenshotMenu_();
    } else {
      this.isContextMenuOpen = false;
      this.isScreenshotMenuOpen = false;
    }
    this.hoverSuppressor_.clear();
    this.cancelGlowAnimation_();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('omniboxEverywhereUnboundedEnabled')) {
      this.unboundedMenuEnabled = this.omniboxEverywhereUnboundedEnabled;
      this.showMenuOnClick = this.omniboxEverywhereUnboundedEnabled;
    }

    // `playGlowAnimation()` flushes its own state transitions synchronously
    // before scheduling `glowAnimationRafId_` / `glowAnimationTimeoutId_`, so
    // any `animationState` change observed here (including a synchronous
    // same-turn toggle back to the prior state) is an external transition.
    if (this.hasUpdated && changedProperties.has('animationState')) {
      this.cancelGlowAnimation_();
    }

    if (changedProperties.has('inputState')) {
      const inToolMode = this.inputState?.activeTool !== ToolMode.kUnspecified;
      this.applyContextButtonBackground =
          this.webuiOmniboxSimplificationEnabled_ && !inToolMode;
    }
    if (this.omniboxEverywhereUnboundedEnabled &&
        ((changedProperties.get('isContextMenuOpen') &&
          !this.isContextMenuOpen) ||
         (changedProperties.get('isScreenshotMenuOpen') &&
          !this.isScreenshotMenuOpen))) {
      this.hoverSuppressor_.activate();
    }

    if (changedProperties.has('isPendingContextUpload')) {
      if (this.isPendingContextUpload) {
        this.showDropdown = false;
        this.result = null;
      } else {
        this.showDropdown = this.computeShowDropdown();
      }
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.focusInput();
    const lensButton =
        this.shadowRoot?.querySelector<HTMLElement>('#lensSearchButton');
    if (lensButton) {
      this.registerHelpBubble(
          'kOmniboxEverywhereLensButtonElementId', lensButton, {
            onHelpBubbleShown: () => {
              this.isLensHelpBubbleShowing = true;
            },
            onHelpBubbleHidden: () => {
              this.isLensHelpBubbleShowing = false;
            },
          });
    }
    installContextMenuToggleCloseListeners(
        this.shadowRoot, () => this.omniboxEverywhereUnboundedEnabled, () => {
          return this.getContextEntrypointElement() as
              ContextualEntrypointAndMenuElement |
              null;
        }, () => this.isContextMenuOpen, () => this.closeContextMenu_());
  }

  override getActiveElement(): Element|null {
    return this.shadowRoot?.activeElement || null;
  }

  override getDropdownElement(): ComposeboxDropdownElement {
    return this.$.matches;
  }

  override getInputElement(): ComposeboxInputElement {
    return this.$.composeboxInput;
  }

  override getPageHandler(): PageHandlerRemote {
    return this.pageHandler_;
  }

  override getSearchboxCallbackRouter(): SearchboxPageCallbackRouter {
    return this.searchboxCallbackRouter_;
  }

  override getSearchboxHandler(): SearchboxPageHandlerRemote {
    return this.searchboxHandler_;
  }

  override getContextEntrypointElement(): ContextualEntrypointAndMenuElement
      |ContextualEntrypointButtonElement|null {
    return this.shadowRoot?.querySelector<ContextualEntrypointAndMenuElement|
                                          ContextualEntrypointButtonElement>(
               '#contextEntrypoint') ||
        null;
  }

  // File inputs remain active even when `showMenuOnClick` is false (native
  // Views menu fallback), so only gate on `contextMenuEnabled`.
  override shouldDisableFileInputs(): boolean {
    return !this.contextMenuEnabled;
  }

  override getFileInputsElement(): ComposeboxFileInputsElement|null {
    return this.shouldDisableFileInputs() ? null : this.$.fileInputs;
  }

  override shouldHideDropdown(): boolean {
    if (this.isPendingContextUpload) {
      return true;
    }
    return super.shouldHideDropdown();
  }

  override computeShowDropdown(): boolean {
    if (this.isPendingContextUpload) {
      return false;
    }
    // Context and screenshot menus render in external windows (either unbounded
    // popups or native Views menus), so opening them does not need to expand
    // the Composebox dropdown (and resizing the host cancels open Views menus).
    return super.computeShowDropdown();
  }

  override onAutocompleteResultChanged(result: AutocompleteResult) {
    if (this.isPendingContextUpload) {
      // Suppress stale / premature autocomplete results from the previous
      // omnibox session while screenshot capture is pending.
      return;
    }
    super.onAutocompleteResultChanged(result);
  }

  override addFileContextFromBrowser(
      uuid: UnguessableToken, fileInfo: SelectedFileInfo) {
    // When a screenshot or file chooser upload finishes, exit the collapsed
    // `isPendingContextUpload` pill state and trigger the entry glow animation
    // plus fresh tab/autocomplete suggestions that were suppressed while the
    // native picker was open.
    const wasPendingContextUpload = this.isPendingContextUpload;
    this.isPendingContextUpload = false;
    super.addFileContextFromBrowser(uuid, fileInfo);
    if (wasPendingContextUpload) {
      this.playGlowAnimation();
      this.refreshTabSuggestions(/*forceRefresh=*/ true);
      this.queryAutocomplete(/* clearMatches= */ true);
    }
  }

  override onInputInput(e: CustomEvent<Event>) {
    this.isPendingContextUpload = false;
    super.onInputInput(e);
  }

  onContextUploadCancelled() {
    this.isPendingContextUpload = false;
    this.refreshTabSuggestions(/*forceRefresh=*/ true);
    this.queryAutocomplete(/* clearMatches= */ true);
  }

  override onContextMenuOpened() {
    this.isContextMenuOpen = true;
    super.onContextMenuOpened();
    this.showDropdown = this.computeShowDropdown();
  }

  // Mirrors ComposeboxMixin.onContextMenuClosed() minus focusInput(); keep in
  // sync. Focusing the input expands the window, so closing the menu at the
  // 480px resting size (or when it's canceled by demotion) would expand it. The
  // app restores focus when the window isn't resting.
  override async onContextMenuClosed(): Promise<void> {
    this.isContextMenuOpen = false;
    this.contextMenuOpened = false;
    this.shareTabsFlyoutOpen = false;
    await this.updateComplete;
    this.showDropdown = this.computeShowDropdown();
  }

  override async keepMenuOpenForMultiSelection(): Promise<void> {
    if (this.omniboxEverywhereUnboundedEnabled) {
      await super.keepMenuOpenForMultiSelection();
      return;
    }
    // When `omniboxEverywhereUnboundedEnabled` is disabled, Omnibox Everywhere
    // uses a native Views context menu rather than an embedded WebUI menu on
    // the entrypoint button.
  }

  override shouldShowDivider(): boolean {
    if (!super.computeShowDropdown()) {
      return false;
    }
    if (this.searchboxLayoutMode === 'TallBottomContext' &&
        !this.showFileCarousel) {
      return false;
    }

    return super.shouldShowDivider();
  }

  /**
   * Enables handling of Fusebox suggestion actions (e.g. contextual tool
   * suggestions like "Turn it into a graphic novel illustration" in image mode)
   * so clicking a suggestion chip fills the prompt into the Composebox rather
   * than falling through to standard URL navigation.
   */
  override shouldHandleSuggestionFuseboxActions(): boolean {
    return true;
  }

  override deleteFile(uuidToDelete: UnguessableToken, fromUserAction?: boolean):
      ComposeboxFile|null {
    const file = super.deleteFile(uuidToDelete, fromUserAction);
    if (!file) {
      return null;
    }

    // Refresh autocomplete suggestions when a context chip is removed by the
    // user so stale contextual matches do not linger in the popup dropdown.
    //
    // TODO(b/562109233): Move this logic to the mixin.
    this.queryAutocomplete(/* clearMatches= */ true);
    return file;
  }

  override onContextualInputStatusChanged(
      token: UnguessableToken, status: ContextUploadStatus,
      errorType: ContextUploadErrorType|null) {
    super.onContextualInputStatusChanged(token, status, errorType);
    // When a tab/file context is unselected or removed via the browser-side
    // context menu, C++ sends `kUploadReplaced`. Omnibox Everywhere needs to
    // explicitly query autocomplete with `clearMatches = true` to refresh
    // suggestions so stale contextual results for the unselected context do
    // not linger. We keep this behavior specific to Omnibox Everywhere to avoid
    // unintentionally triggering re-queries or disrupting other consumers
    // (such as NTP or Lens) that are not reinvoked in the same manner when a
    // new tab or context is added or removed.
    if (status === ContextUploadStatus.kUploadReplaced) {
      this.queryAutocomplete(/* clearMatches= */ true);
    }
  }

  override selectFirstMatch() {
    if (this.result?.matches && this.result.matches.length > 0 &&
        this.result.matches[0]?.allowedToBeDefaultMatch &&
        this.selectedMatchIndex !== -1) {
      this.getDropdownElement().selectFirst();
    }
  }

  override submitQuery() {
    super.submitQuery();
  }

  override hasValidQuery(): boolean {
    // If there is at least one file that supports unimodal search, query is
    // valid.
    if (this.attachedContext.size > 0 &&
        Array.from(this.attachedContext.values())
            .some(file => file.supportsUnimodal)) {
      return true;
    }

    // If an autocomplete match is selected, it's a valid query.
    if (this.selectedMatchIndex >= 0 && !!this.result) {
      return true;
    }

    if (this.input.trim().length > 0) {
      return true;
    }

    return false;
  }

  setInputText(text: string) {
    this.input = text;
    const inputElem = this.getInputElement();
    if (inputElem) {
      inputElem.input = text;
    }
  }

  // Default to 1200ms to cover --glow-animation-delay (150ms),
  // --gradient-burst-duration (1000ms), and a 50ms buffer so the burst fades
  // out before resetting animationState to NONE.
  playGlowAnimation(timeoutMs: number = 1200) {
    this.cancelGlowAnimation_();
    this.animationState = GlowAnimationState.NONE;
    if (this.hasUpdated && this.isUpdatePending) {
      this.performUpdate();
    }
    this.glowAnimationRafId_ = requestAnimationFrame(() => {
      this.glowAnimationRafId_ = null;
      if (this.animationState !== GlowAnimationState.NONE) {
        return;
      }
      this.animationState = GlowAnimationState.EXPANDING;
      if (this.hasUpdated && this.isUpdatePending) {
        this.performUpdate();
      }
      this.glowAnimationTimeoutId_ = setTimeout(() => {
        this.glowAnimationTimeoutId_ = null;
        if (this.animationState === GlowAnimationState.EXPANDING) {
          this.animationState = GlowAnimationState.NONE;
        }
      }, timeoutMs);
    });
  }

  private cancelGlowAnimation_() {
    this.cancelGlowAnimationRaf_();
    this.cancelGlowAnimationTimeout_();
  }

  private cancelGlowAnimationRaf_() {
    if (this.glowAnimationRafId_ !== null) {
      cancelAnimationFrame(this.glowAnimationRafId_);
      this.glowAnimationRafId_ = null;
    }
  }

  private cancelGlowAnimationTimeout_() {
    if (this.glowAnimationTimeoutId_ !== null) {
      clearTimeout(this.glowAnimationTimeoutId_);
      this.glowAnimationTimeoutId_ = null;
    }
  }

  override handleEscapeKeyLogic() {
    this.onCancelClick();
  }
}


declare global {
  interface HTMLElementTagNameMap {
    'omnibox-everywhere-composebox': OmniboxEverywhereComposeboxElement;
  }
}

customElements.define(
    OmniboxEverywhereComposeboxElement.is, OmniboxEverywhereComposeboxElement);
