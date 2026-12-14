// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_components/searchbox/searchbox_dropdown.js';
import '//resources/cr_components/searchbox/searchbox_input.js';
import '//resources/cr_components/searchbox/searchbox_compose_button.js';
import '//resources/cr_components/search/animated_glow.js';
import '//resources/cr_components/composebox/composebox_file_inputs.js';
import '//resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import '//resources/cr_components/composebox/contextual_entrypoint_button.js';
import '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import './profile_icon.js';

import {ContextType, getLoadTimeBoolean, recordContextAdditionMethod, recordContextualElementClickedMetric, recordModelModeSelection, recordToolModeSelection, TabSuggestionsState} from '//resources/cr_components/composebox/common.js';
import type {ComposeboxState, ContextualUpload, SingleTabType, TabUpload} from '//resources/cr_components/composebox/common.js';
import type {ContextualEntrypointAndMenuElement} from '//resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import {HelpBubbleMixinLit} from '//resources/cr_components/help_bubble/help_bubble_mixin_lit.js';
import {ComposeboxContextAddedMethod, GlowAnimationState} from '//resources/cr_components/search/constants.js';
import {DragAndDropHandler} from '//resources/cr_components/search/drag_drop_handler.js';
import type {DragAndDropHost} from '//resources/cr_components/search/drag_drop_host.js';
import {PlaceholderTextCycler} from '//resources/cr_components/searchbox/placeholder_text_cycler.js';
import {SearchboxBrowserProxy} from '//resources/cr_components/searchbox/searchbox_browser_proxy.js';
import type {ComposeClickEventDetail} from '//resources/cr_components/searchbox/searchbox_compose_button.js';
import type {SearchboxDropdownElement} from '//resources/cr_components/searchbox/searchbox_dropdown.js';
import type {SearchboxInputElement} from '//resources/cr_components/searchbox/searchbox_input.js';
import type {SearchboxMixinInterface} from '//resources/cr_components/searchbox/searchbox_mixin.js';
import {SearchboxMixin} from '//resources/cr_components/searchbox/searchbox_mixin.js';
import {SearchboxSelectionMixin} from '//resources/cr_components/searchbox/searchbox_selection_mixin.js';
import {AnchorAlignment} from '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrActionMenuElement} from '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import {I18nMixinLit} from '//resources/cr_elements/i18n_mixin_lit.js';
import {WebUiListenerMixinLit} from '//resources/cr_elements/web_ui_listener_mixin_lit.js';
import {assert, assertNotReachedCase} from '//resources/js/assert.js';
import {EventTracker} from '//resources/js/event_tracker.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import {DriveDisclaimerStatus, SelectionLineState, TabAttachmentSource} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {AutocompleteMatch, AutocompleteResult, DriveUploadError, OmniboxPopupSelection, PageCallbackRouter, PageHandlerInterface, SearchEngineInfo, SelectionDirection, SelectionStep, TabInfo} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {InputType, ModelMode, ToolMode} from '//resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import type {InputState} from '//resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import {MenuSourceType} from '//resources/mojo/ui/base/mojom/menu_source_type.mojom-webui.js';
import type {Url} from '//resources/mojo/url/mojom/url.mojom-webui.js';

import {getCss} from './omnibox.css.js';
import {getHtml} from './omnibox.html.js';
import {browserProxyFactory} from './omnibox_everywhere.mojom-webui.js';
import type {OmniboxEverywhereProfileIconElement} from './profile_icon.js';
import {installContextMenuToggleCloseListeners, PostMenuHoverSuppressor} from './unbounded_menu_utils.js';

// Generic search icon, used until the browser pushes the default search
// engine's icon and when there is no default search engine.
const LOUPE_ICON = '//resources/cr_components/searchbox/icons/search_cr23.svg';

export function getSearchEngineIconPath(
    info: SearchEngineInfo|null|undefined, isDarkMode: boolean): string {
  if (!info) {
    return LOUPE_ICON;
  }
  return isDarkMode ? info.darkModeIconPath : info.iconPath;
}

// Default hold and cross-fade durations for rotating placeholder hints,
// aligned with NTP Realbox's cycling placeholder config (2000ms hold, 250ms
// fade).
const DEFAULT_PLACEHOLDER_CHANGE_INTERVAL_MS = 2000;
const DEFAULT_PLACEHOLDER_FADE_DURATION_MS = 250;

export interface OmniboxEverywhereOmniboxElement {
  $: {
    input: SearchboxInputElement,
    inputWrapper: HTMLElement,
    lensPlaceholder: HTMLElement,
    matches: SearchboxDropdownElement,
    overflowMenuButton: HTMLButtonElement,
    profileIcon: OmniboxEverywhereProfileIconElement,
  };
}

// Note: Copied from omnibox_popup_searchbox.ts.
const OmniboxEverywhereOmniboxElementBase =
    HelpBubbleMixinLit(SearchboxMixin(SearchboxSelectionMixin(
        I18nMixinLit(WebUiListenerMixinLit(CrLitElement)))));

export class OmniboxEverywhereOmniboxElement extends
    OmniboxEverywhereOmniboxElementBase implements DragAndDropHost,
                                                   SearchboxMixinInterface {
  override get isAimButtonVisible(): boolean {
    return this.composeButtonEnabled;
  }

  override get showContextEntrypoint(): boolean {
    return this.isFuseboxEnabled;
  }

  override openContextMenu(): void {
    if (this.omniboxEverywhereUnboundedEnabled) {
      this.pageHandler().activateMetricsFunnel('PlusButton');
      this.isContextMenuOpen = true;
      this.finishAnimations_();
      this.closeScreenshotMenu_();
      const context =
          this.shadowRoot?.querySelector<ContextualEntrypointAndMenuElement>(
              '#context');
      context?.openMenu();
      return;
    }
    this.onContextMenuEntrypointClick_();
  }

  static get is() {
    return 'omnibox-everywhere-omnibox';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      multiLineEnabled: {
        type: Boolean,
        reflect: true,
      },
      singleLineOnInlineAutocomplete: {
        type: Boolean,
      },
      virtualFocusEnabled: {
        type: Boolean,
      },
      placeholderText: {
        type: String,
        reflect: true,
        notify: true,
      },
      searchboxChromeRefreshTheming: {
        type: Boolean,
        reflect: true,
      },
      searchboxSteadyStateShadow: {
        type: Boolean,
        reflect: true,
      },
      searchEngineInfo: {type: Object},
      isDarkMode: {type: Boolean},
      searchboxVoiceSearchEnabled_: {
        type: Boolean,
        reflect: true,
      },
      searchboxLensSearchEnabled_: {
        type: Boolean,
        reflect: true,
      },
      animationState: {
        type: String,
        reflect: true,
      },
      inVoiceSearchMode: {
        type: Boolean,
        reflect: true,
      },
      composeButtonEnabled: {type: Boolean, reflect: true},
      isFuseboxEnabled: {type: Boolean, reflect: true},
      hasUserInput_: {
        type: Boolean,
        reflect: true,
        attribute: 'has-user-input',
      },
      inputState_: {type: Object},
      contextManagementInComposeboxEnabled: {type: Boolean},
      isDraggingFile: {
        reflect: true,
        type: Boolean,
      },
      entrypointName: {type: String},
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
      isOverflowMenuOpen: {
        type: Boolean,
        reflect: true,
      },
      isActive: {
        type: Boolean,
        reflect: true,
        attribute: 'is-active',
      },
      isLensHelpBubbleShowing: {
        type: Boolean,
        reflect: true,
        attribute: 'is-lens-help-bubble-showing',
      },
      showLensPlaceholder_: {type: Boolean},
      omniboxEverywhereUnboundedEnabled: {type: Boolean},
      tabSuggestions_: {type: Array},
      tabSuggestionsState_: {type: Number},
      shareTabsFlyoutOpen: {type: Boolean},
    };
  }

  accessor isActive: boolean = true;
  accessor isLensHelpBubbleShowing: boolean = false;
  protected accessor showLensPlaceholder_: boolean = false;
  accessor omniboxEverywhereUnboundedEnabled: boolean =
      getLoadTimeBoolean('omniboxEverywhereUnboundedEnabled', false);
  protected accessor tabSuggestions_: TabInfo[] = [];
  protected accessor tabSuggestionsState_: TabSuggestionsState =
      TabSuggestionsState.NOT_STARTED;
  accessor shareTabsFlyoutOpen: boolean = false;
  private readonly lensPlaceholderText_: string =
      this.i18n('searchBoxHintLens', '');
  override accessor multiLineEnabled: boolean =
      loadTimeData.getBoolean('searchboxMultiline');
  // Keeps the input on a single line during inline autocomplete when enabled,
  // preventing multiline mode from suppressing the suggestions dropdown.
  override accessor singleLineOnInlineAutocomplete: boolean =
      loadTimeData.getBoolean('singleLineOnInlineAutocomplete');
  override accessor virtualFocusEnabled: boolean =
      loadTimeData.valueExists('omniboxEverywhereVirtualFocusNavigation') &&
      loadTimeData.getBoolean('omniboxEverywhereVirtualFocusNavigation');
  accessor placeholderText: string = '';
  accessor entrypointName: string = 'OmniboxEverywhere';
  accessor isDraggingFile: boolean = false;
  accessor isScreenshotMenuOpen: boolean = false;
  accessor isContextMenuOpen: boolean = false;
  accessor isOverflowMenuOpen: boolean = false;
  protected dragAndDropHandler: DragAndDropHandler;
  protected readonly energyEffectAnimationEnabled_: boolean =
      loadTimeData.getBoolean('energyEffectAnimationEnabled');
  private readonly fileContextEnabled_: boolean =
      loadTimeData.getBoolean('composeboxContextDragAndDropEnabled');
  accessor searchboxChromeRefreshTheming: boolean =
      loadTimeData.getBoolean('searchboxCr23Theming');
  accessor searchboxSteadyStateShadow: boolean =
      loadTimeData.getBoolean('searchboxCr23SteadyStateShadow');
  accessor contextManagementInComposeboxEnabled: boolean =
      loadTimeData.getBoolean('contextManagementInComposeboxEnabled');
  // Default search engine branding, bound by `OmniboxEverywhereAppElement`.
  // Undefined until the browser first pushes it, so branding starts neutral
  // (loupe, no placeholder) and voice search stays available. Null when there
  // is no default search engine (e.g. disabled by policy).
  accessor searchEngineInfo: SearchEngineInfo|null|undefined = undefined;
  accessor isDarkMode: boolean = false;
  protected accessor searchboxVoiceSearchEnabled_: boolean =
      loadTimeData.getBoolean('searchboxVoiceSearch');
  protected accessor searchboxLensSearchEnabled_: boolean =
      loadTimeData.getBoolean('searchboxLensSearch');
  accessor animationState: GlowAnimationState = GlowAnimationState.NONE;
  accessor inVoiceSearchMode: boolean = false;
  protected accessor composeButtonEnabled: boolean =
      loadTimeData.getBoolean('searchboxShowComposeEntrypoint');
  protected accessor isFuseboxEnabled: boolean =
      loadTimeData.getBoolean('isFuseboxEnabled');
  protected accessor hasUserInput_: boolean = false;
  protected accessor inputState_: InputState|null = null;

  private pageHandler_: PageHandlerInterface;
  private callbackRouter_: PageCallbackRouter;
  private autocompleteResultChangedListenerId_: number|null = null;
  private onTabStripChangedListenerId_: number|null = null;
  private inputStateListenerId_: number|null = null;
  private aimPopupEligibilityListenerId_: number|null = null;
  private screenshotMenuClosedListenerId_: number|null = null;
  private onVisibilityChange_ = () => {
    if (document.hidden && this.omniboxEverywhereUnboundedEnabled) {
      this.closeContextMenu_();
      this.closeScreenshotMenu_();
    }
  };
  private hoverSuppressor_ = new PostMenuHoverSuppressor(this);
  private placeholderCycler_: PlaceholderTextCycler|null = null;
  private currentCyclerTextsKey_: string = '';
  private currentCyclerInputEl_: HTMLInputElement|HTMLTextAreaElement|null =
      null;
  private isPlaceholderCycling_: boolean = false;
  private eventTracker_: EventTracker = new EventTracker();
  private registeredLensButton_: HTMLElement|null = null;

  constructor() {
    super();
    const browserProxy = SearchboxBrowserProxy.getInstance();
    this.pageHandler_ = browserProxy.handler;
    this.callbackRouter_ = browserProxy.callbackRouter;
    this.dragAndDropHandler =
        new DragAndDropHandler(this, this.fileContextEnabled_);

    // Intercept action execution (e.g., "Switch to this tab", Chrome Pedals)
    // to ensure that the searchbox input and dropdown results are cleared when
    // an action is triggered. Since Omnibox Everywhere keeps its WebContents
    // alive in the background across hide/show cycles, un-cleared input would
    // otherwise linger into subsequent invocations.
    //
    // Note: `originalExecuteAction` MUST be dispatched before calling
    // `clearAutocompleteMatches()`. `clearAutocompleteMatches()` issues
    // `stopAutocomplete(/*clearResult=*/ true)` which invalidates the result
    // list in C++ `AutocompleteController`; dispatching `originalExecuteAction`
    // first guarantees the browser processes the action against valid matches.
    //
    // TODO(b/565416805): Consider moving executeAction to the mixin
    // and overriding from there.
    const originalExecuteAction =
        this.pageHandler_.executeAction.bind(this.pageHandler_);
    this.pageHandler_.executeAction = (...args) => {
      const result = originalExecuteAction(...args);
      this.setInputText('');
      this.clearAutocompleteMatches();
      return result;
    };
  }

  override connectedCallback() {
    super.connectedCallback();
    document.addEventListener('visibilitychange', this.onVisibilityChange_);
    this.eventTracker_.add(
        document, 'visibilitychange', () => this.updatePlaceholderCycler_());
    this.autocompleteResultChangedListenerId_ =
        this.callbackRouter_.autocompleteResultChanged.addListener(
            this.onAutocompleteResultChanged.bind(this));
    if (this.omniboxEverywhereUnboundedEnabled) {
      this.onTabStripChangedListenerId_ =
          this.callbackRouter_.onTabStripChanged.addListener(() => {
            if (this.isContextMenuOpen) {
              this.refreshTabSuggestions_(/*forceRefresh=*/ true);
            } else {
              this.tabSuggestionsState_ = TabSuggestionsState.NOT_STARTED;
            }
          });
    }
    this.inputStateListenerId_ =
        this.callbackRouter_.onInputStateChanged.addListener(
            (inputState: InputState) => {
              this.inputState_ = inputState;
            });
    this.aimPopupEligibilityListenerId_ =
        this.callbackRouter_.updateAimPopupEligibility.addListener(
            (aiModePrefEnabled: boolean) => {
              this.composeButtonEnabled = aiModePrefEnabled;
              this.isFuseboxEnabled = aiModePrefEnabled;
            });
    this.screenshotMenuClosedListenerId_ =
        this.callbackRouter_.onScreenshotMenuClosed.addListener(() => {
          this.isScreenshotMenuOpen = false;
        });
    // The handler is refused when this page isn't hosted in the popup.
    this.pageHandler_.getInputState()
        .then((response) => {
          this.inputState_ = response.state;
        })
        .catch(() => {});
    this.updateLensHelpBubbleRegistration_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.clearScreenshotPointerupListener_();
    document.removeEventListener('visibilitychange', this.onVisibilityChange_);
    if (this.omniboxEverywhereUnboundedEnabled) {
      this.closeContextMenu_();
      this.closeScreenshotMenu_(/*unboundedAlreadyDismissed=*/ true);
    } else {
      this.isContextMenuOpen = false;
      this.isScreenshotMenuOpen = false;
    }
    this.hoverSuppressor_.clear();
    this.eventTracker_.removeAll();
    if (this.autocompleteResultChangedListenerId_ !== null) {
      this.callbackRouter_.removeListener(
          this.autocompleteResultChangedListenerId_);
      this.autocompleteResultChangedListenerId_ = null;
    }
    if (this.onTabStripChangedListenerId_ !== null) {
      this.callbackRouter_.removeListener(this.onTabStripChangedListenerId_);
      this.onTabStripChangedListenerId_ = null;
    }
    if (this.inputStateListenerId_ !== null) {
      this.callbackRouter_.removeListener(this.inputStateListenerId_);
      this.inputStateListenerId_ = null;
    }
    if (this.aimPopupEligibilityListenerId_ !== null) {
      this.callbackRouter_.removeListener(this.aimPopupEligibilityListenerId_);
      this.aimPopupEligibilityListenerId_ = null;
    }
    if (this.screenshotMenuClosedListenerId_ !== null) {
      this.callbackRouter_.removeListener(this.screenshotMenuClosedListenerId_);
      this.screenshotMenuClosedListenerId_ = null;
    }
    this.placeholderCycler_?.stop();
    this.isPlaceholderCycling_ = false;
    this.registeredLensButton_ = null;
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (!this.inVoiceSearchMode && changedProperties.has('inVoiceSearchMode') &&
        this.animationState === GlowAnimationState.LISTENING) {
      this.animationState = GlowAnimationState.NONE;
    }
    if (!this.canCyclePlaceholders_()) {
      this.showLensPlaceholder_ = false;
    }
    if (this.omniboxEverywhereUnboundedEnabled &&
        ((changedProperties.get('isContextMenuOpen') &&
          !this.isContextMenuOpen) ||
         (changedProperties.get('isScreenshotMenuOpen') &&
          !this.isScreenshotMenuOpen))) {
      this.hoverSuppressor_.activate();
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.$.lensPlaceholder.innerHTML = this.i18nAdvanced(
        'searchBoxHintLens', {substitutions: ['<span></span>']});
    installContextMenuToggleCloseListeners(
        this.shadowRoot, () => this.omniboxEverywhereUnboundedEnabled,
        () => this.getContextEntrypoint_(), () => this.isContextMenuOpen,
        () => this.closeContextMenu_());
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    this.updateLensHelpBubbleRegistration_();
    if (changedProperties.has('multiLineEnabled') ||
        this.$.input?.isUpdatePending) {
      this.$.input.updateComplete.then(() => {
        if (this.isConnected) {
          this.updatePlaceholderCycler_();
        }
      });
      return;
    }
    this.updatePlaceholderCycler_();
  }

  // Keep the Lens help-bubble anchor synced with the conditionally rendered
  // `#lensSearchButton`. Leaving a detached button registered causes
  // `HelpBubbleController.show()` to insert `<help-bubble>` into detached DOM
  // and throw when `focus()` accesses `this.$.buttons`.
  private updateLensHelpBubbleRegistration_() {
    const lensButton =
        this.shadowRoot?.querySelector<HTMLElement>('#lensSearchButton') ??
        null;
    if (lensButton === this.registeredLensButton_) {
      return;
    }
    if (this.registeredLensButton_) {
      this.hideHelpBubble('kOmniboxEverywhereLensButtonElementId');
      this.unregisterHelpBubble('kOmniboxEverywhereLensButtonElementId');
      this.registeredLensButton_ = null;
    }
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
      this.registeredLensButton_ = lensButton;
    }
  }

  focusInput() {
    this.$.input.focus();
  }

  // Returns the current text value of the Omnibox search input. Used by
  // `OmniboxEverywhereAppElement` to seamlessly migrate user-typed queries into
  // the Composebox input field when transitioning into Composebox mode (e.g.
  // when clicking a tool or attaching a tab from the '+' context menu) so typed
  // text is never lost.
  getInputText(): string {
    return this.$.input?.getInputValue() || '';
  }

  setInputText(text: string) {
    this.$.input.setInputText(text);
    this.hasUserInput_ = !!text.trim();
    this.updatePlaceholderCycler_();
  }

  getDropTarget() {
    return this;
  }

  addDroppedFiles(files: FileList) {
    this.processFiles_(files, ComposeboxContextAddedMethod.DRAG_AND_DROP);
  }

  //========================================================================
  // SearchboxMixin abstract method implementations
  //========================================================================

  override getInputElement(): SearchboxInputElement {
    return this.$.input;
  }

  override getDropdownElement(): SearchboxDropdownElement {
    return this.$.matches;
  }

  override getWrapperElement(): HTMLElement {
    return this.$.inputWrapper;
  }

  override pageHandler(): PageHandlerInterface {
    return this.pageHandler_;
  }

  // Because Omnibox Everywhere keeps its WebContents alive in the background
  // across hide/show cycles, input text must be explicitly cleared on match
  // navigation/submission so subsequent invocations start with a clean input.
  override navigateToMatch(matchIndex: number, e: KeyboardEvent|MouseEvent) {
    super.navigateToMatch(matchIndex, e);
    this.setInputText('');
  }

  override openCtrlEnterMatch(matchIndex: number, e: KeyboardEvent) {
    super.openCtrlEnterMatch(matchIndex, e);
    this.setInputText('');
  }

  override onMatchClick() {
    super.onMatchClick();
    this.setInputText('');
  }

  //========================================================================
  // Event handlers
  //========================================================================

  protected onInputFocusin_(e: FocusEvent) {
    this.pageHandler_.onFocusChanged(true);
    // Report text input focus (not the slotted compose button) to the app.
    // A `focusin` moving between two controls inside this shadow tree is not
    // dispatched past it, so the app cannot observe it directly.
    if (e.composedPath().includes(this.$.input.inputElement)) {
      this.fire('text-input-focused');
    }
  }

  override stepCyclesSelection(
      _result: AutocompleteResult|null, _from: OmniboxPopupSelection,
      _direction: SelectionDirection, _step: SelectionStep): boolean {
    // In Omnibox, cycle within the popup matches rather than exiting.
    return false;
  }

  protected isVoiceSearchVirtualFocused_(): boolean {
    return this.selection.state ===
        SelectionLineState.kFocusedButtonVoiceSearch;
  }

  protected isLensSearchVirtualFocused_(): boolean {
    return this.selection.state === SelectionLineState.kFocusedButtonLensSearch;
  }

  protected isProfileVirtualFocused_(): boolean {
    return this.selection.state === SelectionLineState.kFocusedButtonProfile;
  }

  override getAvailableSelections(result: AutocompleteResult|null):
      OmniboxPopupSelection[] {
    const available = super.getAvailableSelections(result);
    if (!result || available.length === 0) {
      return available;
    }
    // The profile button is selectable only when it opens the profile menu.
    if (this.$.profileIcon.isMenuEnabled) {
      available.splice(this.getProfileSelectionIndex_(available), 0, {
        line: -1,
        state: SelectionLineState.kFocusedButtonProfile,
        actionIndex: 0,
      });
    }
    if (this.showVoiceSearchButton_()) {
      available.push({
        line: -1,
        state: SelectionLineState.kFocusedButtonVoiceSearch,
        actionIndex: 0,
      });
    }
    if (this.showLensSearchButton_()) {
      available.push({
        line: -1,
        state: SelectionLineState.kFocusedButtonLensSearch,
        actionIndex: 0,
      });
    }
    return available;
  }

  // Returns where the profile button goes in `available`, the selections from
  // `SearchboxSelectionMixin.getAvailableSelections()`. It ends the input row,
  // right after the AI Mode button. When AI Mode is not selectable (the button
  // is hidden, or the mixin omits it so the first Tab reaches a keyword,
  // action, instant keyword, or pedal), it goes after the suggestions instead,
  // so it never takes that first Tab. Mic and Lens are appended after this, so
  // the end of `available` is still before them.
  private getProfileSelectionIndex_(available: OmniboxPopupSelection[]):
      number {
    const aimIndex = available.findIndex(
        s => s.state === SelectionLineState.kFocusedButtonAim);
    if (aimIndex >= 0) {
      return aimIndex + 1;
    }
    const contextEntrypointIndex = available.findIndex(
        s => s.state === SelectionLineState.kFocusedButtonContextEntrypoint);
    return contextEntrypointIndex >= 0 ? contextEntrypointIndex :
                                         available.length;
  }

  override getSelectionA11yLabel(
      match: AutocompleteMatch|null, selection: OmniboxPopupSelection): string {
    switch (selection.state) {
      case SelectionLineState.kFocusedButtonVoiceSearch:
        return this.i18n('voiceSearchButtonLabel');
      case SelectionLineState.kFocusedButtonLensSearch:
        return this.i18n('lensSearchButtonLabel');
      case SelectionLineState.kFocusedButtonProfile:
        return this.$.profileIcon.getA11yLabel();
      case SelectionLineState.kNormal:
      case SelectionLineState.kKeywordMode:
      case SelectionLineState.kFocusedButtonAction:
      case SelectionLineState.kFocusedButtonRemoveSuggestion:
      case SelectionLineState.kFocusedButtonAim:
      case SelectionLineState.kFocusedButtonContextEntrypoint:
      case SelectionLineState.kCtrlEnter:
      case SelectionLineState.kFocusedButtonContextualChip:
        return super.getSelectionA11yLabel(match, selection);
      default:
        assertNotReachedCase(selection.state);
    }
  }

  override handleVirtualFocusEnter(e: KeyboardEvent): boolean {
    if (this.isVoiceSearchVirtualFocused_()) {
      e.preventDefault();
      const button =
          this.shadowRoot.querySelector<HTMLElement>('#voiceSearchButton');
      assert(button);
      button.click();
      return true;
    }
    if (this.isLensSearchVirtualFocused_()) {
      e.preventDefault();
      const button =
          this.shadowRoot.querySelector<HTMLElement>('#lensSearchButton');
      assert(button);
      button.click();
      return true;
    }
    if (this.isProfileVirtualFocused_()) {
      e.preventDefault();
      this.$.profileIcon.toggleMenu();
      return true;
    }
    return super.handleVirtualFocusEnter(e);
  }

  override async handleKeyNavigation(e: KeyboardEvent) {
    // Unlike Realbox (which has no collapsed-pill cap), Omnibox Everywhere
    // treats Shift+Enter on an empty/whitespace-only input as a no-op:
    // `cr-searchbox-input` trims text for `searchbox-input-empty-changed` so
    // `has-user-input` stays false, while `SearchboxMixin` clears matches so
    // `dropdown-is-visible` becomes false. With both false, `omnibox.css`'s
    // collapsed-pill rule (`height: 44px; white-space: nowrap`) remains active
    // and prevents `field-sizing: content` from growing the `<textarea>`,
    // trapping it in a 44px-locked `\n` state. Once non-whitespace text is
    // present, `has-user-input` unlocks multiline growth and Shift+Enter
    // delegates to `SearchboxMixin` as usual.
    const inputEl = this.getInputElement()?.inputElement;
    if (this.multiLineEnabled && e.key === 'Enter' && e.shiftKey &&
        !e.ctrlKey && !e.altKey && !e.metaKey && !e.isComposing && inputEl &&
        e.composedPath().includes(inputEl) && inputEl.value.trim() === '') {
      e.preventDefault();
      return;
    }
    await super.handleKeyNavigation(e);
  }

  protected searchboxIcon_(): string {
    return getSearchEngineIconPath(this.searchEngineInfo, this.isDarkMode);
  }

  protected showVoiceSearchButton_(): boolean {
    return this.searchboxVoiceSearchEnabled_ && this.searchEngineInfo !== null;
  }

  protected showLensSearchButton_(): boolean {
    return this.isFuseboxEnabled && this.searchboxLensSearchEnabled_;
  }

  protected computePlaceholderText_(): string {
    if (this.placeholderText) {
      return this.placeholderText;
    }
    if (this.isFuseboxEnabled) {
      return this.i18n('searchBoxHintAskOrType');
    }
    return this.searchEngineInfo?.placeholderText ?? '';
  }

  protected onSearchboxInputEmptyChanged_(e: CustomEvent<{value: boolean}>) {
    // `SearchboxMixin` clears `<cr-searchbox-input>` directly via
    // `getInputElement().setInput({text: '', inline: ''})` on `Escape` and
    // `focusout` (and sets text on Mojo `setInputText`) without firing
    // `searchbox-input-text-updated`. Synchronize `hasUserInput_` with the
    // empty state (`!e.detail.value`) so the omnibox and placeholder cycler
    // stay in sync.
    this.hasUserInput_ = !e.detail.value;
    this.updatePlaceholderCycler_();
  }

  private canCyclePlaceholders_(): boolean {
    // Only cycle in the collapsed 1-line pill state while visible and active;
    // stop cycling and reset to the default placeholder when hidden (e.g.
    // closed via Escape), once suggestions open, or when a match is selected.
    return !this.placeholderText && this.isFuseboxEnabled && this.isActive &&
        !document.hidden && !this.dropdownIsVisible && !this.hasUserInput_ &&
        !this.selectedMatch && !this.inKeywordMode && !this.inVoiceSearchMode;
  }

  private computeCyclingPlaceholderTexts_(): string[] {
    if (!this.canCyclePlaceholders_()) {
      return [];
    }
    const texts: string[] = [this.i18n('searchBoxHintAskOrType')];
    if (this.showLensSearchButton_()) {
      texts.push(this.lensPlaceholderText_);
    }
    texts.push(this.i18n('searchBoxHintFileOrImage'));
    if (this.canAddFileContext_()) {
      texts.push(this.i18n('searchBoxHintDragAndDrop'));
    }
    return texts.filter(Boolean);
  }

  private updatePlaceholderCycler_() {
    const inputEl =
        this.$.input?.shadowRoot
            ?.querySelector<HTMLInputElement|HTMLTextAreaElement>('#input') ??
        null;
    if (!inputEl) {
      this.$.input?.updateComplete.then(() => {
        if (this.isConnected) {
          this.updatePlaceholderCycler_();
        }
      });
      return;
    }

    // Also check `!inputEl.value.length` so typing whitespace (e.g. a single
    // space `' '`, where `hasUserInput_` remains false while native
    // `:placeholder-shown` becomes false) immediately stops cycling and hides
    // `#lensPlaceholder`.
    const texts =
        !inputEl.value.length ? this.computeCyclingPlaceholderTexts_() : [];
    const shouldCycle = texts.length > 1;

    if (!shouldCycle) {
      if (this.isPlaceholderCycling_) {
        this.placeholderCycler_?.stop();
        this.isPlaceholderCycling_ = false;
      }
      this.showLensPlaceholder_ = false;
      inputEl.placeholder = this.inKeywordMode ?
          (this.inputKeywordModel?.placeholder || '') :
          this.computePlaceholderText_();
      return;
    }

    const textsKey = texts.join('\n');
    if (!this.placeholderCycler_ || this.currentCyclerTextsKey_ !== textsKey ||
        this.currentCyclerInputEl_ !== inputEl) {
      this.placeholderCycler_?.stop();
      this.placeholderCycler_ = new PlaceholderTextCycler(
          inputEl, texts, DEFAULT_PLACEHOLDER_CHANGE_INTERVAL_MS,
          DEFAULT_PLACEHOLDER_FADE_DURATION_MS, {
            animationTarget: this.$.input.$.mirrorContainer,
            onPlaceholderChange: (placeholder: string) => {
              this.showLensPlaceholder_ =
                  placeholder === this.lensPlaceholderText_;
            },
          });
      this.currentCyclerTextsKey_ = textsKey;
      this.currentCyclerInputEl_ = inputEl;
      this.isPlaceholderCycling_ = false;
    }

    if (!this.isPlaceholderCycling_) {
      this.isPlaceholderCycling_ = true;
      this.placeholderCycler_.start();
    }
  }

  protected onSearchboxInputTextUpdated_(
      e: CustomEvent<{value: string, isComposing: boolean}>) {
    this.hasUserInput_ = !!e.detail.value.trim();
    this.onSearchboxInputTextUpdated(e);
    this.updatePlaceholderCycler_();
  }

  protected async onVoiceSearchButtonClick_() {
    this.animationState = GlowAnimationState.NONE;
    await this.updateComplete;
    this.animationState = GlowAnimationState.LISTENING;
    this.inVoiceSearchMode = true;
    this.dispatchEvent(
        new Event('open-voice-search', {bubbles: true, composed: true}));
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
        this.closeScreenshotMenu_();
      } else {
        this.isScreenshotMenuOpen = false;
      }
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
      this.finishAnimations_();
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
    this.finishAnimations_();
    const rect = anchor.getBoundingClientRect();
    this.pageHandler_.showScreenshotMenu({
      x: Math.round(rect.left),
      y: Math.round(rect.top),
      width: Math.round(rect.width),
      height: Math.round(rect.height),
    });
  }

  private closeContextMenu_() {
    this.getContextEntrypoint_()?.closeMenu();
    this.isContextMenuOpen = false;
  }

  private closeScreenshotMenu_(unboundedAlreadyDismissed: boolean = false) {
    this.getScreenshotMenu_()?.close(unboundedAlreadyDismissed);
    this.isScreenshotMenuOpen = false;
  }

  private prepareForContextUpload_() {
    this.hoverSuppressor_.activate();
    this.closeContextMenu_();
    this.closeScreenshotMenu_();
    this.clearAutocompleteMatches();
  }

  protected onScreenshotMenuClose_() {
    if (this.omniboxEverywhereUnboundedEnabled && this.isScreenshotMenuOpen) {
      this.hoverSuppressor_.activate();
    }
    this.isScreenshotMenuOpen = false;
  }

  protected onScreenshotEntireScreenClick_() {
    if (this.omniboxEverywhereUnboundedEnabled) {
      this.prepareForContextUpload_();
    } else {
      this.getScreenshotMenu_()?.close();
    }
    this.pageHandler_.startScreenshare(/*preferEntireScreen=*/ true);
  }

  protected onScreenshotWindowClick_() {
    if (this.omniboxEverywhereUnboundedEnabled) {
      this.prepareForContextUpload_();
    } else {
      this.getScreenshotMenu_()?.close();
    }
    this.pageHandler_.startScreenshare(/*preferEntireScreen=*/ false);
  }

  protected onScreenshotRegionClick_() {
    if (this.omniboxEverywhereUnboundedEnabled) {
      this.prepareForContextUpload_();
    } else {
      this.getScreenshotMenu_()?.close();
    }
    this.pageHandler_.captureRegionScreenshot();
  }

  protected isScreenshotCommandEnabled_(): boolean {
    return !this.inputState_?.disabledInputTypes.includes(InputType.kLensImage);
  }

  private getScreenshotMenu_(): CrActionMenuElement|null {
    return this.shadowRoot?.querySelector<CrActionMenuElement>(
               '#screenshotMenu') ||
        null;
  }

  private wasOverflowMenuOpenOnPointerDown_: boolean = false;
  private overflowMenuPointerType_: string = '';

  protected onOverflowMenuPointerdown_(e: PointerEvent) {
    if (e.button !== 0) {
      return;
    }
    e.preventDefault();
    this.wasOverflowMenuOpenOnPointerDown_ = this.isOverflowMenuOpen;
    this.overflowMenuPointerType_ = e.pointerType;
  }

  protected onOverflowMenuPointercancel_() {
    this.wasOverflowMenuOpenOnPointerDown_ = false;
  }

  protected onOverflowMenuClick_(e: MouseEvent) {
    // A click with `detail` 0 wasn't produced by a pointer: it came from the
    // keyboard (Enter/Space) or a programmatic click(). Telling the browser
    // lets a keyboard-opened menu select its first item.
    const sourceType = e.detail === 0             ? MenuSourceType.kKeyboard :
        this.overflowMenuPointerType_ === 'touch' ? MenuSourceType.kTouch :
                                                    MenuSourceType.kMouse;
    const wasOpen =
        this.wasOverflowMenuOpenOnPointerDown_ || this.isOverflowMenuOpen;
    this.wasOverflowMenuOpenOnPointerDown_ = false;
    this.overflowMenuPointerType_ = '';
    if (wasOpen) {
      // The click that dismissed the native menu should not reopen it.
      this.isOverflowMenuOpen = false;
      return;
    }
    this.isOverflowMenuOpen = true;
    this.finishAnimations_();
    // `rect` is in WebUI viewport coordinates (CSS DIPs); the browser converts
    // it to screen coordinates to anchor the native menu.
    const rect = this.$.overflowMenuButton.getBoundingClientRect();
    browserProxyFactory.getInstance().handler.showOverflowMenu(
        {
          x: Math.round(rect.left),
          y: Math.round(rect.top),
          width: Math.round(rect.width),
          height: Math.round(rect.height),
        },
        sourceType);
  }

  // Close menus and clear matches immediately; `OmniboxEverywhereFileSelector`
  // defers presenting the native picker until Blink finishes tearing down the
  // unbounded popup window (`DidPresentFrameAfterDismissal()`).
  protected onOpenImageUpload_(e: Event) {
    recordContextualElementClickedMetric(
        this.entrypointName, 'ClassicPopup', ContextType.IMAGE);
    if (this.omniboxEverywhereUnboundedEnabled) {
      e.stopPropagation();
      this.prepareForContextUpload_();
      browserProxyFactory.getInstance().handler.openFileUploadDialog(
          /*isImage=*/ true);
    }
  }

  protected onOpenFileUpload_(e: Event) {
    recordContextualElementClickedMetric(
        this.entrypointName, 'ClassicPopup', ContextType.FILE);
    if (this.omniboxEverywhereUnboundedEnabled) {
      e.stopPropagation();
      this.prepareForContextUpload_();
      browserProxyFactory.getInstance().handler.openFileUploadDialog(
          /*isImage=*/ false);
    }
  }

  protected onFileChange_(e: CustomEvent<{files: FileList}>) {
    this.processFiles_(
        e.detail.files, ComposeboxContextAddedMethod.CONTEXT_MENU);
  }

  protected onSearchboxInputFilesPasted_(e: CustomEvent<{files: FileList}>) {
    this.processFiles_(e.detail.files, ComposeboxContextAddedMethod.COPY_PASTE);
  }

  // Files are attached as AI Mode context, so they can only be added when AI
  // Mode is available and policy allows sharing context with search.
  protected canAddFileContext_(): boolean {
    return this.fileContextEnabled_ && this.isFuseboxEnabled;
  }

  protected onInputWrapperDragover_(e: DragEvent) {
    this.dragAndDropHandler.handleDragOver(e);
    // Keep calling preventDefault() via `handleDragOver` so Blink treats the
    // drag as handled by the page (instead of navigating the WebContents on
    // drop), and set `dropEffect = 'none'` when file context cannot be added so
    // the OS shows the no-drop cursor instead of the copy (+) cursor.
    if (!this.canAddFileContext_() && e.dataTransfer) {
      e.dataTransfer.dropEffect = 'none';
    }
  }

  // The drag-and-drop handler stays enabled when AI Mode is unavailable, so it
  // keeps calling preventDefault() on drops and a drop can't navigate this
  // WebContents to the file. Hide its glow in that case, since the drop does
  // nothing.
  protected computeGlowAnimationState_(): GlowAnimationState {
    if (this.animationState === GlowAnimationState.DRAGGING &&
        !this.canAddFileContext_()) {
      return GlowAnimationState.NONE;
    }
    return this.animationState;
  }

  private processFiles_(
      files: FileList|null,
      contextAdditionMethod: ComposeboxContextAddedMethod) {
    if (!files || files.length === 0 || !this.canAddFileContext_()) {
      return;
    }
    recordContextAdditionMethod(contextAdditionMethod, 'OmniboxEverywhere');

    this.openComposebox_(Array.from(files, (file) => ({file})));
  }

  private openComposebox_(
      uploads: ContextualUpload[] = [], mode: number = ToolMode.kUnspecified,
      model: number = ModelMode.kUnspecified, error?: DriveUploadError) {
    if (this.omniboxEverywhereUnboundedEnabled) {
      // Close the context and screenshot menus before hiding the searchbox,
      // otherwise an open menu remains in the DOM and intercepts clicks to the
      // composebox.
      this.closeContextMenu_();
      this.closeScreenshotMenu_();
    }
    this.fire<ComposeboxState>('open-composebox', {
      text: this.$.input.inputElement.value,
      files: uploads,
      mode: mode,
      model: model,
      error: error,
      smartTabSharingActive: false,
    });
    // Clear searchbox input so stale text does not linger behind composebox.
    this.setInputText('');
  }

  private async openComposeboxWithMode_(mode?: number, model?: number) {
    this.animationState = GlowAnimationState.NONE;
    await this.updateComplete;
    this.animationState = GlowAnimationState.LISTENING;
    setTimeout(() => {
      this.openComposebox_([], mode, model);
    }, 300);
  }

  protected onAddTabContext_(e: CustomEvent<{
    id: number,
    title: string,
    url: Url,
    delayUpload: boolean,
    origin?: TabAttachmentSource,
    singleTabType?: SingleTabType,
  }>) {
    recordContextualElementClickedMetric(
        this.entrypointName, 'ClassicPopup', ContextType.TAB);
    recordContextAdditionMethod(
        ComposeboxContextAddedMethod.CONTEXT_MENU, 'OmniboxEverywhere');

    const attachment: TabUpload = {
      tabId: e.detail.id,
      url: e.detail.url,
      title: e.detail.title,
      delayUpload: e.detail.delayUpload,
      origin: e.detail.origin ?? TabAttachmentSource.kContextMenu,
      singleTabType: e.detail.singleTabType,
    };
    this.openComposebox_([attachment]);
  }

  protected onToolClick_(e: CustomEvent<{toolMode: number}>) {
    const toolMode = e.detail.toolMode;
    recordToolModeSelection(toolMode, this.entrypointName, 'ClassicPopup');
    this.openComposeboxWithMode_(toolMode);
  }

  protected onModelClick_(e: CustomEvent<{model: number}>) {
    recordModelModeSelection(
        e.detail.model, this.entrypointName, 'ClassicPopup');
    this.openComposeboxWithMode_(ToolMode.kUnspecified, e.detail.model);
  }

  protected async onOpenDriveUpload_() {
    if (this.omniboxEverywhereUnboundedEnabled) {
      this.getContextEntrypoint_()?.closeMenu();
      this.isContextMenuOpen = false;
    }
    recordContextualElementClickedMetric(
        this.entrypointName, 'ClassicPopup', ContextType.DRIVE);
    const {status} = await this.pageHandler().getDriveDisclaimerStatus();
    if (status === DriveDisclaimerStatus.kRestricted) {
      return;
    }

    const {response} = await this.pageHandler().onDriveUploadClicked();
    if (response.files.length > 0 || response.error !== null) {
      recordContextAdditionMethod(
          ComposeboxContextAddedMethod.CONTEXT_MENU, 'OmniboxEverywhere');
      this.openComposebox_(
          response.files, ToolMode.kUnspecified, ModelMode.kUnspecified,
          response.error ?? undefined);
    }
  }

  protected onComposeClick_(e: CustomEvent<ComposeClickEventDetail>) {
    this.pageHandler().activateMetricsFunnel('AiModeButton');

    const isSearch = this.selectedMatch?.isSearchType ?? true;
    if (!isSearch) {
      this.setInputText('');
    }
    const queryText = isSearch ? this.$.input.inputElement.value.trim() : '';

    if (queryText) {
      this.pageHandler().notifySessionStarted();
      // TODO(crbug.com/548024751): Add metrics here like normal omnibox and
      // realbox.
      this.pageHandler().submitQuery(
          queryText, e.detail.button, false, /* altKey */
          e.detail.ctrlKey, e.detail.metaKey, e.detail.shiftKey,
          /* isVoiceSearch */ false);
      this.clearAutocompleteMatches();
      this.setInputText('');
    } else {
      this.openComposeboxWithMode_();
    }
  }

  protected onContextMenuEntrypointClick_(e?: CustomEvent<{
    anchorRect?: {x: number, y: number, width: number, height: number},
  }>) {
    this.pageHandler().activateMetricsFunnel('PlusButton');
    this.isContextMenuOpen = true;
    this.finishAnimations_();
    if (this.omniboxEverywhereUnboundedEnabled) {
      this.closeScreenshotMenu_();
      return;
    }
    // `anchorRect` is in WebUI viewport coordinates (CSS DIPs). Forward the
    // full bounding box so C++ can translate it to screen coordinates and
    // position the native context menu.
    const rect = e?.detail?.anchorRect ||
        this.shadowRoot?.querySelector('#context')?.getBoundingClientRect();
    if (rect) {
      browserProxyFactory.getInstance().handler.showContextActionMenu({
        x: Math.round(rect.x),
        y: Math.round(rect.y),
        width: Math.round(rect.width),
        height: Math.round(rect.height),
      });
    }
  }

  protected onContextMenuOpened_() {
    this.isContextMenuOpen = true;
  }

  protected onContextMenuClosed_() {
    if (this.omniboxEverywhereUnboundedEnabled && this.isContextMenuOpen) {
      this.hoverSuppressor_.activate();
    }
    this.isContextMenuOpen = false;
  }

  protected onContextMenuEntrypointHover_() {
    this.refreshTabSuggestions_();
  }

  protected onRequestTabSuggestionsLoad_() {
    this.refreshTabSuggestions_(/*forceRefresh=*/ true);
  }

  private async refreshTabSuggestions_(forceRefresh: boolean = false) {
    if (!forceRefresh &&
        this.tabSuggestionsState_ !== TabSuggestionsState.NOT_STARTED) {
      return;
    }
    this.tabSuggestionsState_ = TabSuggestionsState.LOADING;
    const response = await this.pageHandler_.getRecentTabs();
    this.tabSuggestions_ = response?.tabs ? [...response.tabs] : [];
    this.tabSuggestionsState_ = TabSuggestionsState.LOADED;
  }

  protected async onGetTabPreview_(e: CustomEvent<{
    tabId: number,
    onPreviewFetched: (previewDataUrl: string) => void,
  }>) {
    const {previewDataUrl} =
        await this.pageHandler_.getTabPreview(e.detail.tabId);
    if (previewDataUrl) {
      e.detail.onPreviewFetched(previewDataUrl);
    }
  }

  protected onShareTabsFlyoutOpenChanged_(e: CustomEvent<{open: boolean}>) {
    this.shareTabsFlyoutOpen = e.detail.open;
  }

  private getContextEntrypoint_(): ContextualEntrypointAndMenuElement|null {
    return this.shadowRoot?.querySelector<ContextualEntrypointAndMenuElement>(
               '#context') ||
        null;
  }
  // Fast-forwards active shadow root animations so native menu anchor rects are
  // sampled at their final resting positions.
  private finishAnimations_() {
    this.shadowRoot?.getAnimations().forEach(a => a.finish());
  }

  onContextMenuClosed() {
    this.isContextMenuOpen = false;
  }

  onOverflowMenuClosed() {
    this.isOverflowMenuOpen = false;
  }

  // `cr-action-menu` returns focus to the profile button when the profile menu
  // closes. While the dropdown is visible, keys act on the virtual selection,
  // so move focus back to the input. The input's blur cleared the selection's
  // screen reader label, so narrate the profile button again if it still has
  // virtual focus. The menu also closes after this element is removed (e.g.
  // when switching to the composebox) and when Omnibox Everywhere hides or,
  // in persistent mode, stays visible but inactive; leave focus and narration
  // alone then.
  protected onProfileMenuClose_() {
    if (!this.isConnected || document.hidden || !this.isActive ||
        !this.virtualFocusEnabled || !this.dropdownIsVisible) {
      return;
    }
    this.focusInput();
    if (this.isProfileVirtualFocused_()) {
      this.narrateSelection(this.selection);
    }
  }

  // Blink suppresses `focusout` when `blur()` runs after the window has already
  // lost focus, so dismiss the dropdown and any in-flight query explicitly.
  onDemoted() {
    if (!this.dropdownIsVisible && this.activeQueryId === -1) {
      return;
    }
    super.onInputWrapperFocusout(
        new FocusEvent('focusout', {relatedTarget: null}));
  }

  override onInputWrapperFocusout(e: FocusEvent) {
    // Native menus take focus from the WebContents while open; keep the
    // searchbox state (input, matches) intact until they close.
    if (this.isContextMenuOpen || this.isScreenshotMenuOpen ||
        this.isOverflowMenuOpen || this.$.profileIcon.isMenuOpen) {
      return;
    }
    super.onInputWrapperFocusout(e);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'omnibox-everywhere-omnibox': OmniboxEverywhereOmniboxElement;
  }
}

customElements.define(
    OmniboxEverywhereOmniboxElement.is, OmniboxEverywhereOmniboxElement);
