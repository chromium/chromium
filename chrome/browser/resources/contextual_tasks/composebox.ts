// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './contextual_tasks_inner_composebox.js';
import '//resources/cr_components/composebox/composebox_dropdown.js';
import '//resources/cr_components/localized_link/localized_link.js';

import {GlifAnimationState} from '//resources/cr_components/composebox/common.js';
import type {PageHandlerRemote} from '//resources/cr_components/composebox/composebox.mojom-webui.js';
import {LensOverlayDismissalSource} from '//resources/cr_components/composebox/composebox.mojom-webui.js';
import {ComposeboxProxyImpl} from '//resources/cr_components/composebox/composebox_proxy.js';
import {createAutocompleteMatch} from '//resources/cr_components/search/autocomplete_match_utils.js';
import {GlowAnimationState, VoiceSearchState} from '//resources/cr_components/search/constants.js';
import {I18nMixinLit} from '//resources/cr_elements/i18n_mixin_lit.js';
import {assert} from '//resources/js/assert.js';
import {EventTracker} from '//resources/js/event_tracker.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import type {AutocompleteMatch, AutocompleteResult, PageCallbackRouter as SearchboxPageCallbackRouter, PageHandlerRemote as SearchboxPageHandlerRemote} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {InputState} from '//resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import {InputType, ToolMode} from '//resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import type {UnguessableToken} from '//resources/mojo/mojo/public/mojom/base/unguessable_token.mojom-webui.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {getCss} from './composebox.css.js';
import {getHtml} from './composebox.html.js';
import {IconType} from './contextual_tasks.mojom-webui.js';
import type {InjectedInput} from './contextual_tasks.mojom-webui.js';
import type {ContextualTasksInnerComposeboxElement} from './contextual_tasks_inner_composebox.js';

const CAROUSEL_HEIGHT_PADDING = 18;

const ICON_TYPE_TO_NAME: {[id: number]: string} = {
  [IconType.kUnspecified]: 'unspecified',
  [IconType.kAdd]: 'add',
  [IconType.kFormatQuoteFilled]: 'quoteFilled',
  [IconType.kImage]: 'image',
  [IconType.kFollowUp]: 'followUp',
  [IconType.kDrivePdf]: 'drivePdf',
  [IconType.kCheck]: 'check',
  [IconType.kInvertedFormatQuoteFilled]: 'invertedQuoteFilled',
};

function recordVoiceSearchAction(voiceSearchState: VoiceSearchState) {
  const metricsService = chrome.histograms || chrome.metricsPrivate;
  if (!metricsService) {
    return;
  }

  metricsService.recordEnumerationValue(
      'ContextualTasks.VoiceSearch.StateV2', voiceSearchState,
      VoiceSearchState.MAX_VALUE + 1);
}

function createGhostMatch(): AutocompleteMatch {
  const match = createAutocompleteMatch({
    type: 'SEARCH_SUGGEST',
    isSearchType: true,
    iconPath:
        (document.documentElement.hasAttribute('webui-rounded-icons') ?
             '//resources/cr_components/searchbox/icons/search_spark.svg' :
             '//resources/cr_components/searchbox/icons/search_spark_old.svg'),
  });
  match.suggestTemplate.primaryText.text = '\u200b';
  return match;
}
interface PendingInjectedSubmit {
  input: string;
  attachedTokens: Set<UnguessableToken>;
}

export interface ContextualTasksComposeboxElement {
  $: {
    composebox: ContextualTasksInnerComposeboxElement,
    composeboxContainer: HTMLElement,
  };
}

export class ContextualTasksComposeboxElement extends I18nMixinLit
(CrLitElement) {
  static get is() {
    return 'contextual-tasks-composebox';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      inNlm: {
        type: Boolean,
        reflect: true,
      },
      enableNativeZeroStateSuggestions: {type: Boolean},
      isZeroState: {
        type: Boolean,
        reflect: true,
      },
      isSidePanel: {
        type: Boolean,
        reflect: true,
      },
      isLensOverlayShowing: {
        type: Boolean,
        reflect: true,
      },
      isOverlayOpenForAimVisualSearch: {
        type: Boolean,
        reflect: true,
      },
      composeboxHeight_: {type: Number},
      composeboxDropdownHeight_: {type: Number},
      isComposeboxFocused_: {
        type: Boolean,
        reflect: true,
      },
      voiceSearchCoherenceEnabled_: {
        type: Boolean,
        reflect: true,
      },
      zeroStateSuggestions_: {type: Object},
      inputState_: {
        type: Object,
      },
      isLoading_: {
        type: Boolean,
        reflect: true,
      },
      inputEnabled: {
        type: Boolean,
        reflect: true,
      },
      showSuggestionsActivityLink_: {
        type: Boolean,
        reflect: true,
      },
      inVoiceSearchMode_: {
        type: Boolean,
        reflect: true,
      },
      inToolMode_: {
        type: Boolean,
        reflect: true,
      },
      selectedMatchIndex_: {type: Number},
      lensButtonDisabled_: {type: Boolean},
      energyEffectEnabled_: {type: Boolean, reflect: true},
      energyEffectAnimationEnabled_: {type: Boolean, reflect: true},
      glifAnimationState_: {type: String},
    };
  }
  accessor enableNativeZeroStateSuggestions: boolean = false;
  accessor inNlm: boolean = false;
  accessor inToolMode_: boolean = false;
  accessor isZeroState: boolean = false;
  accessor isSidePanel: boolean = false;
  accessor isLensOverlayShowing: boolean = false;
  accessor isOverlayOpenForAimVisualSearch: boolean = false;
  accessor inputEnabled: boolean = true;
  private focusRetryCount_ = 0;
  private focusAnimationFrameId_: number|null = null;

  protected accessor zeroStateSuggestions_: AutocompleteResult = {
    queryId: -1,
    input: '',
    suggestionGroupsMap: {},
    matches: Array(5).fill(null).map(() => createGhostMatch()),
    smartComposeInlineHint: null,
    showAimActivityLink: false,
    showPopupWithoutMatches: false,
    sequenceId: 0,
  };
  /* If suggestions are loading. Set this any time that should hide suggestions
   * while load next set of suggestions (after attaching image, etc.)
   */
  accessor isLoading_ = true;
  protected accessor composeboxHeight_: number = 0;
  protected accessor composeboxDropdownHeight_: number = 0;
  protected accessor isComposeboxFocused_: boolean = false;
  protected accessor voiceSearchCoherenceEnabled_: boolean =
      loadTimeData.getBoolean(
          'voiceSearchCoherenceCobrowsingComposeboxEnabled');
  protected accessor inputState_: InputState|null = null;
  protected accessor showSuggestionsActivityLink_: boolean = false;
  protected accessor inVoiceSearchMode_: boolean = false;
  protected accessor selectedMatchIndex_: number = -1;
  protected readonly enableFileHint_: boolean =
      loadTimeData.getBoolean('enableFileHint');
  protected accessor lensButtonDisabled_: boolean = false;
  private searchboxHandler_: SearchboxPageHandlerRemote;
  private eventTracker_: EventTracker = new EventTracker();
  private pageHandler_: PageHandlerRemote;
  private searchboxCallbackRouter_: SearchboxPageCallbackRouter;
  private searchboxListenerIds_: number[] = [];
  private pendingInjectedSubmit_: PendingInjectedSubmit|null = null;
  private injectInputGeneration_: number = 0;
  // Tracks the resize of the composebox to provide height updates.
  private resizeObserver_: ResizeObserver|null = null;
  // Glif animation should trigger when:
  // - One time when the panel loads/opens zero state
  // - A query is submitted through the nextbox
  // Animation should NOT trigger when:
  // - User submits a query into zero state/the window switches to
  //   non-zero state
  // - User clicks on a suggestion
  private forceSkipSubmitGlifAnimation_: boolean = false;
  protected readonly caretAnimationsEnabled_: boolean =
      loadTimeData.getBoolean('caretAnimationEnabled');
  protected readonly smartTabSharingVisible_: boolean =
      loadTimeData.getBoolean('composeboxSmartTabSharingVisible');
  protected readonly contextManagementInComposeboxEnabled_: boolean =
      loadTimeData.getBoolean('contextManagementInComposeboxEnabled');
  protected readonly clearAllInputsWhenSubmittingQuery_: boolean =
      loadTimeData.getBoolean('clearAllInputsWhenSubmittingQuery');
  protected accessor energyEffectEnabled_: boolean =
      loadTimeData.getBoolean('energyEffectEnabled');
  // The use of energyEffectEnabled to set energyEffectAnimationEnabled_ is
  // intentional. This is to align the gating properties for energy effects
  // across all surfaces (= Nextbox, Omnibox, and Realbox).
  protected accessor energyEffectAnimationEnabled_: boolean =
      loadTimeData.getBoolean('energyEffectEnabled');
  protected accessor glifAnimationState_: GlifAnimationState =
      GlifAnimationState.INELIGIBLE;

  constructor() {
    super();
    this.pageHandler_ = ComposeboxProxyImpl.getInstance().handler;
    this.searchboxCallbackRouter_ =
        ComposeboxProxyImpl.getInstance().searchboxCallbackRouter;
    this.searchboxHandler_ = ComposeboxProxyImpl.getInstance().searchboxHandler;
  }

  override connectedCallback() {
    super.connectedCallback();
    this.searchboxListenerIds_.push(
        this.searchboxCallbackRouter_.onInputStateChanged.addListener(
            (inputState: InputState) => {
              this.inputState_ = inputState;
            }));
    const composebox = this.$.composebox;
    if (composebox) {
      // Do not play the glow animation if opening on a thread.
      if (!this.isZeroState) {
        composebox.animationState = GlowAnimationState.NONE;
        this.glifAnimationState_ = GlifAnimationState.INELIGIBLE;
      }
      this.eventTracker_.add(
          composebox, 'can-submit-files-and-input-changed',
          (e: CustomEvent<{canSubmitFilesAndInput: boolean}>) => {
            this.revalidatePendingSubmit_();
            if (e.detail.canSubmitFilesAndInput &&
                this.pendingInjectedSubmit_) {
              this.cancelPendingSubmit_();
              if (!composebox.errorMessage) {
                composebox.submitQuery();
              }
            }
            this.fire('update-tooltip-visibility');
          });
      this.eventTracker_.add(composebox, 'input', () => {
        this.cancelPendingSubmit_();
      });
      this.eventTracker_.add(composebox, 'close-composebox', () => {
        this.cancelPendingSubmit_();
      });
      this.eventTracker_.add(composebox, 'composebox-focus-in', () => {
        this.isComposeboxFocused_ = true;
      });
      this.eventTracker_.add(composebox, 'composebox-focus-out', () => {
        this.isComposeboxFocused_ = false;
        if (composebox.animationState === GlowAnimationState.SUBMITTING ||
            composebox.animationState === GlowAnimationState.LISTENING) {
          return;
        }
        composebox.animationState = GlowAnimationState.NONE;
      });
      this.eventTracker_.add(composebox, 'composebox-submit', () => {
        // Don't play the submit animation when transitioning away from zero
        // state or on match click.
        if (this.isZeroState || this.forceSkipSubmitGlifAnimation_) {
          this.forceSkipSubmitGlifAnimation_ = false;
          composebox.animationState = GlowAnimationState.NONE;
          this.glifAnimationState_ = GlifAnimationState.INELIGIBLE;
          this.clearInputAndFocus(/* querySubmitted= */ true);
          return;
        }
        // Force animation to replay visibly on subsequent submissions.
        composebox.animationState = GlowAnimationState.NONE;
        this.glifAnimationState_ = GlifAnimationState.INELIGIBLE;
        requestAnimationFrame(() => {
          composebox.animationState = GlowAnimationState.SUBMITTING;
        });
        this.clearInputAndFocus(/* querySubmitted= */ true);
      });
      this.eventTracker_.add(composebox, 'match-click', () => {
        this.forceSkipSubmitGlifAnimation_ = true;
      });
      this.eventTracker_.add(
          composebox, 'carousel-resize', (e: CustomEvent<{height: number}>) => {
            if (e.detail.height !== undefined) {
              const height = e.detail.height ?
                  e.detail.height + CAROUSEL_HEIGHT_PADDING :
                  0;
              composebox.style.setProperty('--carousel-height', `${height}px`);
              this.fire('update-tooltip-visibility');
            }
          });
      this.eventTracker_.add(
          composebox, 'composebox-resize',
          (e: CustomEvent<{height: number}>) => {
            if (e.detail.height !== undefined) {
              this.composeboxHeight_ = e.detail.height;
            }
          });

      this.eventTracker_.add(
          composebox.getDropTarget(), 'on-context-files-changed', () => {
            this.revalidatePendingSubmit_();
            this.fire('update-tooltip-visibility');
          });

      this.eventTracker_.add(
          composebox, 'composebox-voice-search-start', () => {
            this.cancelPendingSubmit_();
            this.startVoiceSearch();
            recordVoiceSearchAction(
                VoiceSearchState.VOICE_SEARCH_BUTTON_CLICKED);
          });

      this.eventTracker_.add(
          composebox, 'composebox-system-voice-search-start', () => {
            this.cancelPendingSubmit_();
          });

      this.eventTracker_.add(
          composebox, 'composebox-voice-search-transcription-success', () => {
            this.endVoiceSearch();
            recordVoiceSearchAction(VoiceSearchState.SUCCESSFUL_TRANSCRIPT);
          });

      this.eventTracker_.add(
          composebox, 'composebox-voice-search-error', () => {
            recordVoiceSearchAction(VoiceSearchState.VOICE_SEARCH_ERROR);
          });
      this.eventTracker_.add(
          composebox, 'composebox-voice-search-error-and-canceled', () => {
            this.endVoiceSearch();
            recordVoiceSearchAction(
                VoiceSearchState.VOICE_SEARCH_ERROR_AND_CANCELED);
          });
      this.eventTracker_.add(
          composebox, 'composebox-voice-search-user-canceled', () => {
            this.endVoiceSearch();
            recordVoiceSearchAction(VoiceSearchState.VOICE_SEARCH_CANCELED);
          });

      this.fire('update-tooltip-visibility', {height: composebox.offsetHeight});

      this.resizeObserver_ = new ResizeObserver(() => {
        this.composeboxHeight_ = composebox.offsetHeight;
        this.fire('composebox-height-update', {height: this.composeboxHeight_});
      });
      this.resizeObserver_.observe(composebox);
    }
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.cancelPendingSubmit_();
    if (this.resizeObserver_) {
      this.resizeObserver_.disconnect();
      this.resizeObserver_ = null;
    }
    this.eventTracker_.removeAll();
    this.searchboxListenerIds_.forEach(
        id => assert(this.searchboxCallbackRouter_.removeListener(id)));
    this.searchboxListenerIds_ = [];
  }

  // Must have `$` access in updated to avoid violating Lit contract since
  // `willUpdate` runs before `render`, which will cause `$` to not be
  // populated yet.
  override async updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (changedProperties.has('isZeroState')) {
      if (this.isZeroState) {
        // Opening zero state triggers animation.
        this.$.composebox.animationState = GlowAnimationState.SUBMITTING;
        const limitingEnabled =
            loadTimeData.getBoolean('contextMenuAnimationLimitingEnabled');
        if (limitingEnabled) {
          const {canShow: allowed} =
              await this.pageHandler_.canShowNextboxAnimation();
          if (allowed) {
            this.glifAnimationState_ = GlifAnimationState.STARTED;
            this.pageHandler_.recordNextboxAnimationImpression(true);
          } else {
            this.glifAnimationState_ = GlifAnimationState.INELIGIBLE;
            this.pageHandler_.recordNextboxAnimationImpression(false);
          }
        } else {
          this.glifAnimationState_ = GlifAnimationState.STARTED;
          this.pageHandler_.recordNextboxAnimationImpression(true);
        }
      } else {
        this.glifAnimationState_ = GlifAnimationState.INELIGIBLE;
      }
      if (this.isZeroState && !this.isSidePanel) {
        // Get zero state autocomplete matches. In the side panel, we wait for
        // an update about whether an auto-chip will be added before querying
        // autocomplete.
        this.$.composebox.queryAutocomplete(/*clearMatches=*/ false);
      }
    }
    if (changedProperties.has('isSidePanel')) {
      this.toggleAttribute('show-lens-button', this.shouldShowLensButton_());
    }
  }

  private startVoiceSearch() {
    this.inVoiceSearchMode_ = true;
  }

  private endVoiceSearch() {
    this.inVoiceSearchMode_ = false;
  }

  protected shouldShowSuggestions_() {
    return this.isZeroState && !this.inNlm;
  }

  protected isDropdownNeeded_() {
    return !this.shouldShowSuggestions_();
  }

  protected shouldShowLensButton_() {
    return this.isSidePanel &&
        loadTimeData.getBoolean('supportsLensButtonInComposebox');
  }

  get inputState() {
    return this.inputState_;
  }

  protected getInputPlaceholder_() {
    return this.isOverlayOpenForAimVisualSearch &&
            !this.$.composebox.hasFiles() ?
        loadTimeData.getString('composeboxHintTextLensOverlay') :
        '';
  }

  // Called when the inner composebox suggestion activity link should be
  // shown or hidden. That is calculated based on results and
  // `showDropdown_`.
  protected onShowSuggestionActivityLink_(e: CustomEvent<boolean>) {
    this.showSuggestionsActivityLink_ = e.detail;
  }

  protected onSuggestionActivityLinkClicked_(e: CustomEvent<{event: Event}>) {
    e.detail.event.preventDefault();
    const anchor = e.detail.event.target as HTMLAnchorElement;
    if (anchor && anchor.href) {
      this.pageHandler_.navigateUrl(anchor.href);
    }
  }

  protected onInputStateChanged_(e: CustomEvent<{inputState: InputState}>) {
    this.inToolMode_ = this.inputState?.activeTool !== ToolMode.kUnspecified;
    const disabledTypes = e.detail.inputState?.disabledInputTypes || [];
    if (disabledTypes.includes(InputType.kLensImage)) {
      this.pageHandler_.closeLensOverlayFromWebUI(
          LensOverlayDismissalSource.kContextualTasksImageUploadsDisabled);
      this.lensButtonDisabled_ = true;
      return;
    }
    this.lensButtonDisabled_ = false;
    this.fire('update-tooltip-visibility');
  }

  protected onSuggestionsResultChanged_(e: CustomEvent<AutocompleteResult>) {
    this.isLoading_ = false;
    this.zeroStateSuggestions_ = e.detail;
  }

  // Handle keyboard events on the suggestions dropdown.
  protected onDropdownKeydown_(e: KeyboardEvent) {
    if (e.key === 'Enter') {
      this.navigateToMatch_(this.selectedMatchIndex_, /*viaKeyboard=*/ true);
      e.preventDefault();
      e.stopPropagation();
    }
    if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
      e.preventDefault();
      e.stopPropagation();
    }
  }

  // TODO(crbug.com/:494603388): This function definition should be updated: It should be
  // `FocusIn` and use `CustomEvent<number>`. However, this means `composebox_match.ts`
  // and its event needs to be updated, too.
  protected onMatchFocusin_(e: CustomEvent<{index: number}>) {
    this.selectedMatchIndex_ = e.detail.index;
  }

  private navigateToMatch_(index: number, viaKeyboard: boolean) {
    const match = this.zeroStateSuggestions_?.matches[index];

    if (match) {
      this.searchboxHandler_.openAutocompleteMatch(
          /*resultSequenceId=*/ this.zeroStateSuggestions_.sequenceId,
          /*line=*/ index,
          /*url=*/ match.destinationUrl,
          /*areMatchesShowing=*/ true,
          /*mouseButton=*/ 0, {
            altKey: false,
            ctrlKey: false,
            metaKey: false,
            shiftKey: false,
          },
          /*viaKeyboard=*/ viaKeyboard);
    }
    this.clearInputAndFocus(/* querySubmitted= */ true);
    this.selectedMatchIndex_ = -1;
  }

  override focus() {
    this.$.composebox.focusInput();
  }

  clearInputAndFocus(querySubmitted: boolean = false): void {
    this.cancelPendingSubmit_();
    const hadContent = this.$.composebox.input.trim().length > 0 ||
        this.$.composebox.hasFiles();

    // When submitting a query, clear all inputs. When refocusing or starting a
    // new thread, only clear typed text and manual attachments to keep the
    // auto-suggested tab.
    if (querySubmitted) {
      this.$.composebox.clearAllInputs(
          querySubmitted, /* shouldBlockAutoSuggestedTabs= */ false);
    } else {
      this.$.composebox.clearInputsForNewThread();
    }
    this.$.composebox.focusInput();

    // Unconditionally clearing matches wipes out the zero state suggestions
    // when transitioning into or updating the zero state. Therefore, only clear
    // matches if the query was submitted or if the composebox is not in zero
    // state.
    if (querySubmitted || !this.isZeroState) {
      this.$.composebox.clearAutocompleteMatches();
      return;
    }

    // Since the composebox is being rendered in zero state, fetch new zero
    // state suggestions IFF there weren't already suggestions to prevent a
    // flicker.
    if (hadContent) {
      this.$.composebox.queryAutocomplete(/*clearMatches=*/ true);
    }
  }

  setIsLoadingForTesting(isLoading: boolean) {
    this.isLoading_ = isLoading;
  }

  async startExpandAnimation() {
    const composebox = this.$.composebox;
    composebox.animationState = GlowAnimationState.NONE;
    await composebox.updateComplete;
    // Force a reflow to ensure the animation restarts.
    composebox.offsetHeight;
    composebox.animationState = GlowAnimationState.EXPANDING;
  }

  protected onOpenImageUpload_() {
    this.pageHandler_.handleFileUpload(true);
  }

  protected onOpenFileUpload_() {
    this.pageHandler_.handleFileUpload(false);
  }

  async injectInput(input: InjectedInput) {
    this.cancelPendingSubmit_();
    const generation = this.injectInputGeneration_;
    if (input.fileToken) {
      const iconId = input.iconId;
      const thumbnail = input.thumbnail ?
          ('chrome://image?url=' + encodeURIComponent(input.thumbnail)) :
          '';
      this.$.composebox.injectInput(
          input.title ?? '', thumbnail, input.fileToken, input.supportsUnimodal,
          iconId !== IconType.kUnspecified ?
              ICON_TYPE_TO_NAME[iconId as number] :
              undefined);
    }

    if (input.queryText !== undefined && input.queryText !== null) {
      this.$.composebox.setInputProgrammatically(
          input.queryText, input.submitAfterInjection);
    }
    const candidate: PendingInjectedSubmit|null = input.submitAfterInjection ?
        {
          input: this.$.composebox.input,
          attachedTokens: new Set(this.$.composebox.attachedContext.keys()),
        } :
        null;
    // Wait for update so composebox can properly uppdate its input.
    await this.$.composebox.updateComplete;

    if (!candidate || generation !== this.injectInputGeneration_ ||
        !this.isPendingSubmitValid_(candidate)) {
      return;
    }
    if (!this.$.composebox.canSubmitFilesAndInput) {
      if (!this.$.composebox.fileUploadsComplete) {
        this.pendingInjectedSubmit_ = candidate;
      }
      return;
    }
    this.$.composebox.submitQuery();
  }

  private cancelPendingSubmit_() {
    this.pendingInjectedSubmit_ = null;
    this.injectInputGeneration_++;
  }

  private isPendingSubmitValid_(pending: PendingInjectedSubmit): boolean {
    const composebox = this.$.composebox;
    if (composebox.input !== pending.input || !composebox.hasValidQuery() ||
        composebox.attachedContext.size !== pending.attachedTokens.size) {
      return false;
    }
    for (const token of pending.attachedTokens) {
      if (!composebox.attachedContext.has(token)) {
        return false;
      }
    }
    return true;
  }

  private revalidatePendingSubmit_() {
    if (this.pendingInjectedSubmit_ &&
        !this.isPendingSubmitValid_(this.pendingInjectedSubmit_)) {
      this.cancelPendingSubmit_();
    }
  }

  deleteFile(fileToken: UnguessableToken) {
    this.$.composebox.deleteFile(fileToken);
  }

  onInputStateUpdate(
      toolKey?: number, modelKey?: number, _data?: Record<string, unknown>) {
    // Reject non-integers, negatives, and >= 2^31 because Mojo's JS int32
    // encoder wraps values >= 2^31 to negative.
    if (toolKey !== undefined && toolKey !== null &&
        Number.isInteger(toolKey) && toolKey >= 0 && toolKey <= 0x7fffffff) {
      if (this.inputState_) {
        this.inputState_ = {
          ...this.inputState_,
          activeTool: toolKey,
        };
      }

      this.inToolMode_ =
          (this.inputState_?.activeTool ?? toolKey) !== ToolMode.kUnspecified;

      this.searchboxHandler_.setActiveToolMode(toolKey, /*isSetByAim=*/ true);
    }

    if (modelKey !== undefined && modelKey !== null &&
        Number.isInteger(modelKey) && modelKey >= 0 && modelKey <= 0x7fffffff) {
      if (this.inputState_) {
        this.inputState_ = {
          ...this.inputState_,
          activeModel: modelKey,
        };
      }
      this.searchboxHandler_.setActiveModelMode(
          modelKey,
          /*isSetByAim=*/ true);
    }
  }

  getComposebox() {
    return this.$.composebox;
  }

  get isComposeboxFocusedForTesting() {
    return this.isComposeboxFocused_;
  }

  get composeboxHeightForTesting() {
    return this.composeboxHeight_;
  }

  get selectedMatchIndexForTesting() {
    return this.selectedMatchIndex_;
  }

  set zeroStateSuggestionsForTesting(val: AutocompleteResult) {
    this.zeroStateSuggestions_ = val;
  }

  get resizeObserverForTesting() {
    return this.resizeObserver_;
  }

  get inToolModeForTesting() {
    return this.inToolMode_;
  }

  tryFocus() {
    if (this.focusAnimationFrameId_ !== null) {
      cancelAnimationFrame(this.focusAnimationFrameId_);
      this.focusAnimationFrameId_ = null;
    }
    this.focusRetryCount_ = 0;
    this.runFocusLoop_();
  }

  private runFocusLoop_() {
    this.focus();
    if (this.isInputFocused_()) {
      this.focusAnimationFrameId_ = null;
      this.fire('composebox-focused');
    } else if (this.focusRetryCount_ < 10) {
      this.focusRetryCount_++;
      this.focusAnimationFrameId_ =
          requestAnimationFrame(() => this.runFocusLoop_());
    } else {
      this.focusAnimationFrameId_ = null;
    }
  }

  private isInputFocused_(): boolean {
    const inputEl = this.$.composebox.getInputElement()?.inputElement;
    return inputEl ?
        (inputEl.getRootNode() as ShadowRoot).activeElement === inputEl :
        false;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'contextual-tasks-composebox': ContextualTasksComposeboxElement;
  }
}

customElements.define(
    ContextualTasksComposeboxElement.is, ContextualTasksComposeboxElement);
