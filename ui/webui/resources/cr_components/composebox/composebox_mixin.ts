// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {SearchAnimatedGlowElement} from '//resources/cr_components/search/animated_glow.js';
import {ComposeboxContextAddedMethod, GlowAnimationState} from '//resources/cr_components/search/constants.js';
import {DragAndDropHandler} from '//resources/cr_components/search/drag_drop_handler.js';
import type {DragAndDropHost} from '//resources/cr_components/search/drag_drop_host.js';
import {getInstance as getAnnouncerInstance} from '//resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
import {I18nMixinLit} from '//resources/cr_elements/i18n_mixin_lit.js';
import type {I18nMixinLitInterface} from '//resources/cr_elements/i18n_mixin_lit.js';
import {assert, assertNotReached, assertNotReachedCase} from '//resources/js/assert.js';
import {EventTracker} from '//resources/js/event_tracker.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {hasKeyModifiers} from '//resources/js/util.js';
import type {CrLitElement, PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {InputSource, QueryActionOverride, SuggestInventory} from '//resources/mojo/components/omnibox/browser/fusebox_action.mojom-webui.js';
import type {AutocompleteMatch, AutocompleteResult, PageCallbackRouter as SearchboxPageCallbackRouter, PageHandlerRemote as SearchboxPageHandlerRemote, SelectedFileInfo, SmartComposeStats, TabInfo} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {DriveDisclaimerStatus, DriveUploadError, InputMethod, TabAttachmentSource} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {SuggestStyle} from '//resources/mojo/components/omnibox/browser/suggest_template_info.mojom-webui.js';
import type {BigBuffer} from '//resources/mojo/mojo/public/mojom/base/big_buffer.mojom-webui.js';
import type {UnguessableToken} from '//resources/mojo/mojo/public/mojom/base/unguessable_token.mojom-webui.js';
import type {Url} from '//resources/mojo/url/mojom/url.mojom-webui.js';

import {ComposeboxFile, ComposeboxFileValidationError, ComposeboxInputModel, ContextType, ContextualSearchInputStateDeletionType, FILE_VALIDATION_ERRORS_MAP, getFileMimeType, getLoadTimeBoolean, getLoadTimeInteger, hasAllowedInputs, isContextUploadStatusTerminal, isHeifImage, isValidTabId, mapUploadErrorToProcessFilesError, ProcessFilesError, recordBoolean, recordContextAdditionMethod, recordContextualElementClickedMetric, recordEnumerationValue, recordInputTypeShown, recordModelModeSelection, recordModelModeShown, recordRichImageSuggestClicked, recordSingleTabMenuItemAction, recordToolModeSelection, recordToolModeShown, recordUserAction, SingleTabMenuItemAction, SingleTabType, SubmitButtonIconType, TabSuggestionsState} from './common.js';
import type {BrowserFileUpload, ComposeboxFuseboxActionRequest, ComposeboxState, ContextualUpload, DriveUpload, TabUpload} from './common.js';
import type {PageHandlerRemote} from './composebox.mojom-webui.js';
import {AimButtonMode} from './composebox_aim_button.js';
import type {ComposeboxDropdownElement} from './composebox_dropdown.js';
import type {ComposeboxFileInputsElement} from './composebox_file_inputs.js';
import type {ComposeboxInputElement} from './composebox_input.js';
// <if expr="not is_android">
import {ComposeboxProxyImpl} from './composebox_proxy.js';
// </if>
import {ContextUploadStatus, InputType, ModelMode, ToolMode} from './composebox_query.mojom-webui.js';
import type {ContextUploadErrorType, InputState} from './composebox_query.mojom-webui.js';
import type {ComposeboxVoiceSearchElement, VoicePermissionPromptState} from './composebox_voice_search.js';
import {ContextualEntrypointAndMenuElement} from './contextual_entrypoint_and_menu.js';
import type {ContextualEntrypointButtonElement} from './contextual_entrypoint_button.js';
import {WindowProxy} from './window_proxy.js';

const PERMISSION_PROMPT_CSS_CLASS = 'permission-prompt-showing';



type Constructor<T> = new (...args: any[]) => T;

function dedupeTabs(restoredTabs: TabInfo[], recentTabs: TabInfo[]): TabInfo[] {
  const restoredUrlMap = new Map(restoredTabs.map(t => [t.tabId, t.url]));
  return recentTabs.filter(t => {
    const restoredUrl = restoredUrlMap.get(t.tabId);
    return restoredUrl !== t.url;
  });
}

function isBrowserFileUpload(file: ContextualUpload):
    file is BrowserFileUpload {
  return 'token' in file && 'fileInfo' in file;
}

// Returns true when `state` matches a default-constructed `omnibox::InputState`
// returned by `getInputState()` before an `InputStateModel` exists. Uses
// optional chaining because some WebUI tests resolve `getInputState()` with
// partial mock objects.
function isUnpopulatedInputState(state: InputState): boolean {
  return !(state.allowedModels?.length) && !(state.allowedTools?.length) &&
      !(state.allowedInputTypes?.length) && !(state.disabledTools?.length) &&
      !(state.disabledModels?.length) && !(state.disabledInputTypes?.length) &&
      !(state.toolConfigs?.length) && !(state.modelConfigs?.length) &&
      !(state.inputTypeConfigs?.length) && !state.toolsSectionConfig &&
      !state.modelSectionConfig &&
      (!state.maxInputsByType ||
       Object.keys(state.maxInputsByType).length === 0) &&
      (state.activeTool ?? ToolMode.kUnspecified) === ToolMode.kUnspecified &&
      (state.activeModel ?? ModelMode.kUnspecified) ===
      ModelMode.kUnspecified &&
      !state.maxTotalInputs && !state.hintText;
}

export const ComposeboxEmbedderMixin =
    <T extends Constructor<CrLitElement>>(superClass: T): T&
    Constructor<I18nMixinLitInterface>&
    Constructor<ComposeboxEmbedderMixinInterface> => {
      class ComposeboxEmbedderMixin extends I18nMixinLit
      (superClass) implements ComposeboxEmbedderMixinInterface,
                              DragAndDropHost {
        static get properties() {
          return {
            addedTabsIds: {type: Object},
            animationState: {
              reflect: true,
              type: String,
            },
            disableCaretColorAnimation: {
              type: Boolean,
              reflect: true,
            },
            disableVoiceSearchAnimation: {type: Boolean},
            isDraggingFile: {
              reflect: true,
              type: Boolean,
            },
            enableImageContextualSuggestions: {
              reflect: true,
              type: Boolean,
            },
            smartComposeEnabled: {
              reflect: true,
              type: Boolean,
            },
            submitting: {type: Boolean},
            showContextMenuDescription: {type: Boolean},
            smartTabSharingActive: {type: Boolean},
            smartTabSharingVisible: {type: Boolean},
            composeboxContextMenuTooltipsEnabled: {type: Boolean},
            contextManagementInComposeboxEnabled: {
              reflect: true,
              type: Boolean,
            },
            showMenuOnClick: {type: Boolean},
            unboundedMenuEnabled: {type: Boolean},
            submitButtonIconType: {type: String},
            canSubmitFilesAndInput: {
              type: Boolean,
              reflect: true,
            },
            contextMenuEnabled: {type: Boolean, reflect: true},
            errorMessage: {type: String},
            attachedContext: {type: Object},
            fileUploadsComplete: {
              type: Boolean,
              reflect: true,
            },
            hasAllowedInputs: {
              type: Boolean,
              reflect: true,
            },
            input: {type: String},
            inputPlaceholder: {type: String, reflect: true},
            inputState: {type: Object},
            inToolMode: {
              type: Boolean,
              reflect: true,
            },
            inVoiceSearchMode: {
              type: Boolean,
              reflect: true,
            },
            maxSuggestions: {type: Number},
            receivedSpeech: {type: Boolean},
            result: {type: Object},
            shareTabsFlyoutOpen: {type: Boolean},
            searchboxLayoutMode: {
              type: String,
              reflect: true,
            },
            /**
             * Generic flag indicating a "Next" searchbox (Realbox Next, Omnibox
             * Next, etc.). Used for all styling and behavior shared across
             * 'Next' searchbox implementations.
             */
            searchboxNextEnabled: {
              type: Boolean,
              reflect: true,
            },
            selectedMatchIndex: {type: Number},
            showDropdown: {
              reflect: true,
              type: Boolean,
            },
            dropdownNeeded: {type: Boolean},
            richImageSuggestionsEnabled: {type: Boolean},
            clearAllInputsWhenSubmittingQuery: {type: Boolean},
            closeOnEscape: {type: Boolean},
            composeboxNoFlickerSuggestionsFix: {type: Boolean},
            composeboxSkillsEnabled: {type: Boolean},
            queryZpsOnLoad: {type: Boolean},
            showFileCarousel: {
              reflect: true,
              type: Boolean,
            },
            showVoiceSearch: {type: Boolean},
            suggestionActivityEnabled: {type: Boolean},
            isOblongShape: {type: Boolean},
            smartComposeInlineHint: {type: String},
            smartComposeStats: {type: Object},
            recentTabId: {type: Number},
            state: {type: Object},
            submitEnabled: {
              reflect: true,
              type: Boolean,
            },
            tabSuggestions: {type: Array},
            tabSuggestionsState: {type: Number},
            aimThreadRestoredTabs: {type: Array},
            tabDeselectionEnabled: {type: Boolean},
            tabStateUnificationEnabled: {type: Boolean},
            transcript: {type: String},
            hasVoiceSearchError: {type: Boolean},
            isVoicePermissionPromptOpen: {type: Boolean},
            voiceSearchCoherenceEnabled: {type: Boolean},
            isListening: {type: Boolean, reflect: true},
            tabFaviconChipsToCoinsEnabled: {type: Boolean},
            energyEffectEnabled: {
              reflect: true,
              type: Boolean,
            },
            energyEffectAnimationEnabled: {
              reflect: true,
              type: Boolean,
            },
            willFulfillInAim: {
              reflect: true,
              type: Boolean,
            },
          };
        }

        accessor animationState: GlowAnimationState = GlowAnimationState.NONE;
        accessor disableCaretColorAnimation: boolean = false;
        accessor disableVoiceSearchAnimation: boolean = false;
        // Blocks autocomplete updates after a query has been submitted or
        // clicked. This prevents the dropdown from briefly flashing open due to
        // late-arriving autocomplete updates or automatic focus restoration
        // before navigation completes.
        accessor submitting: boolean = false;
        // Current tabs attached to composebox for this turn (query).
        accessor addedTabsIds: Map<number, UnguessableToken> = new Map();
        // Persistent tabs from previous queries/turns in this conversation
        // (that AIM has confirmed that it has received), OR tabs that were part
        // of a past historical conversation that was loaded.
        accessor aimThreadRestoredTabs: TabInfo[] = [];
        accessor isDraggingFile: boolean = false;
        accessor enableImageContextualSuggestions: boolean =
            loadTimeData.getBoolean('composeboxShowImageSuggest');
        accessor smartComposeEnabled: boolean =
            loadTimeData.getBoolean('composeboxSmartComposeEnabled');
        accessor smartTabSharingActive: boolean = false;
        accessor smartTabSharingVisible: boolean =
            getLoadTimeBoolean('composeboxSmartTabSharingVisible', false);
        accessor richImageSuggestionsEnabled: boolean =
            getLoadTimeBoolean('composeboxRichImageSuggestionsEnabled', false);
        accessor contextManagementInComposeboxEnabled: boolean =
            getLoadTimeBoolean('contextManagementInComposeboxEnabled', false);
        accessor composeboxContextMenuTooltipsEnabled: boolean =
            getLoadTimeBoolean('composeboxContextMenuTooltipsEnabled', false);
        accessor tabDeselectionEnabled: boolean = getLoadTimeBoolean(
            'composeboxContextMenuEnableTabDeselection', false);
        accessor tabStateUnificationEnabled: boolean =
            getLoadTimeBoolean('composeboxTabStateUnificationEnabled', true);
        accessor showContextMenuDescription: boolean =
            getLoadTimeBoolean('composeboxShowContextMenuDescription', false);
        accessor showMenuOnClick: boolean = true;
        accessor unboundedMenuEnabled: boolean = false;
        accessor recentTabId: number|null = null;
        // If voice search error scrim is showing:
        accessor hasVoiceSearchError: boolean = false;
        accessor isVoicePermissionPromptOpen: boolean = false;
        // Voice search is listening if there is no error, no permission prompt
        // is showing, and voice search overlay is open (and active).
        accessor isListening: boolean = false;
        accessor voiceSearchCoherenceEnabled: boolean = false;
        accessor tabFaviconChipsToCoinsEnabled: boolean =
            loadTimeData.getBoolean('tabFaviconChipsToCoinsEnabled');
        accessor energyEffectEnabled: boolean = false;
        accessor energyEffectAnimationEnabled: boolean = false;
        accessor willFulfillInAim: boolean =
            !getLoadTimeBoolean('dynamicAimFulfillmentEnabled', false);
        accessor canSubmitFilesAndInput: boolean = true;
        /**
         * When true (e.g. in Omnibox Everywhere / Loomnibox), each submission
         * is an independent one-shot query rather than a multi-turn
         * conversation thread in the same page. Forces clearing all attached
         * input, modes, and restored tabs upon query submission, and skips
         * caching submitted tabs across turns.
         */
        accessor clearAllInputsWhenSubmittingQuery: boolean = false;
        accessor closeOnEscape: boolean = true;
        accessor composeboxNoFlickerSuggestionsFix: boolean = false;
        accessor composeboxSkillsEnabled: boolean =
            getLoadTimeBoolean('composeboxSkillsEnabled', false);
        accessor contextMenuEnabled: boolean =
            loadTimeData.getBoolean('composeboxShowContextMenu');
        accessor errorMessage: string = '';
        // Context (files/tabs) added by the user for the current turn (query).
        accessor attachedContext: Map<UnguessableToken, ComposeboxFile> =
            new Map();
        accessor fileUploadsComplete: boolean = true;
        accessor hasAllowedInputs: boolean = false;
        accessor input: string = '';
        accessor inputState: InputState|null = null;
        accessor inputPlaceholder: string =
            this.getDefaultComposePlaceholder_();
        accessor inToolMode: boolean = false;
        accessor submitButtonIconType: SubmitButtonIconType =
            SubmitButtonIconType.UPWARD;
        // Indicates if voice search overlay is open. Does not indicate if it
        // is 'listening'. This is because there might be an error scrim showing
        // (see `hasVoiceSearchError`), making voice search not 'listening'.
        accessor inVoiceSearchMode: boolean = false;
        accessor maxSuggestions: number|null = null;
        accessor receivedSpeech: boolean = false;
        accessor result: AutocompleteResult|null = null;
        // Keeps track of whether the "Share Tabs" submenu/flyout in the context
        // menu is open. This state is owned by the mixin so that it can be
        // reset when the context menu is closed, and passed down to keep the
        // child menu's rendering in sync.
        accessor shareTabsFlyoutOpen: boolean = false;
        accessor suggestionActivityEnabled: boolean = true;
        accessor searchboxLayoutMode: string = '';
        accessor searchboxNextEnabled: boolean = false;
        accessor queryZpsOnLoad: boolean = true;
        accessor selectedMatchIndex: number = -1;
        accessor showDropdown: boolean =
            loadTimeData.getBoolean('composeboxShowZps');
        accessor dropdownNeeded: boolean = true;
        accessor showFileCarousel: boolean = false;
        accessor isOblongShape: boolean = false;
        // Attribute that can be set by parent to enable/disable voice search
        // overlay. `inVoiceSearchMode` indicates if voice search overlay is (at
        // least) open.
        accessor showVoiceSearch: boolean = false;
        accessor smartComposeInlineHint: string = '';
        accessor smartComposeStats: SmartComposeStats = {
          enabled: loadTimeData.getBoolean('composeboxSmartComposeEnabled'),
          shownCount: 0,
          acceptedCount: 0,
          charactersAccepted: 0,
          shownLength: 0,
        };
        accessor state: ComposeboxState|null = null;
        accessor submitEnabled: boolean = false;
        accessor tabSuggestions: TabInfo[] = [];
        accessor tabSuggestionsState: TabSuggestionsState =
            TabSuggestionsState.NOT_STARTED;
        accessor transcript: string = '';

        contextMenuDescriptionEnabled: boolean =
            getLoadTimeBoolean('composeboxShowContextMenuDescription', false);
        dynamicAimFulfillmentEnabled: boolean =
            getLoadTimeBoolean('dynamicAimFulfillmentEnabled', false);
        browserTabContextAdded: boolean = false;
        earlyTerminalUploads: Map<UnguessableToken, ContextUploadStatus> =
            new Map();
        dragAndDropEnabled: boolean =
            loadTimeData.getBoolean('composeboxContextDragAndDropEnabled');
        composeboxSource: string = loadTimeData.getString('composeboxSource');
        maxFileCount: number =
            loadTimeData.getInteger('composeboxFileMaxCount');
        maxFileSize: number = loadTimeData.getInteger('composeboxFileMaxSize');
        maxImageFileSize: number =
            getLoadTimeInteger('composeboxImageMaxSize', 20 * 1024 * 1024);
        limitAllImages: boolean =
            getLoadTimeBoolean('composeboxLimitAllImages', true);
        attachmentFileTypes: string[] =
            loadTimeData.getString('composeboxAttachmentFileTypes').split(',');
        imageFileTypes: string[] =
            loadTimeData.getString('composeboxImageFileTypes').split(',');
        contextMenuOpened: boolean = false;
        hasCachedSubmittedTabsThisTurn: boolean = false;
        eventTracker: EventTracker = new EventTracker();
        selectedMatch: AutocompleteMatch|null = null;
        searchboxListenerIds: number[] = [];
        showZps: boolean = loadTimeData.getBoolean('composeboxShowZps');
        suggestInventory: SuggestInventory|null = null;
        showTypedSuggest: boolean =
            loadTimeData.getBoolean('composeboxShowTypedSuggest');
        // Tracks the latest query sent for autocompletion. Used to filter out
        // stale results. `activeQueryId` is reset to -1 when the last query
        // needs to be abandoned.
        activeQueryId: number = -1;
        lastQueriedInput: string = '';
        haveReceivedSynchronousAutocompleteResponse: boolean = false;
        lensSendRawFileMediaTypesEnabled: boolean =
            loadTimeData.getBoolean('lensSendRawFileMediaTypesEnabled');
        dragAndDropHandler: DragAndDropHandler;
        private pendingTabSuggestionNeedsRefresh_: boolean = false;
        private fuseboxChipHint_: string|null = null;
        // Monotonically increasing to avoid reusing IDs for `activeQueryId`.
        private nextQueryId_: number = 0;
        // One sentinel per in-flight request that may attach a delayed tab:
        // an `addTabContext()` call, or `updateState()` awaiting
        // `getInputState()`. Cleared wholesale by
        // `resetDelayedTabContextRequests_()` to cancel them.
        private readonly pendingDelayedTabRequests_: Set<object> = new Set();
        private smartComposeAnnounceTimeout_: number|null = null;
        private pendingAimEntryFocus_: boolean = false;
        // Holds the `ComposeboxState` created by `handleFuseboxAction()` when
        // dynamic AIM fulfillment is enabled, until `updated()` consumes it.
        // Matching by reference lets `applyState_()` preserve the active model
        // and AI Mode instead of resetting `kUnspecified` to SRP
        // (`will_fulfill_in_aim = false`).
        private preserveModelForState_: ComposeboxState|null = null;
        // Incremented on `onInputStateChanged` pushes and disconnect so late
        // `getInputState()` pulls cannot overwrite newer state or cross
        // reconnect boundaries.
        private inputStateVersion_: number = 0;
        // Monotonic IDs for `getInputState()` pulls so out-of-order concurrent
        // pulls cannot overwrite a newer pull without an aborted pull starving
        // an earlier in-flight initialization pull.
        private nextInputStatePullId_: number = 0;
        private lastAppliedInputStatePullId_: number = 0;
        // Incremented on disconnect so async flows spanning `await` abort on
        // disconnect+reconnect.
        private connectionGeneration_: number = 0;
        private shouldResetInputHeightOnUpdate_: boolean = false;
        private shouldUnselectDropdownOnUpdate_: boolean = false;
        // <if expr="not is_android">
        private smartTabSharingUpdateGeneration_: number = 0;
        // </if>

        // =====================================================================
        // Lifecycle Hooks
        // =====================================================================

        constructor(...args: any[]) {
          super(...args);
          this.dragAndDropHandler =
              new DragAndDropHandler(this, this.dragAndDropEnabled);
        }

        override connectedCallback() {
          super.connectedCallback();

          this.searchboxListenerIds = [
            this.getSearchboxCallbackRouter()
                .autocompleteResultChanged.addListener(
                    this.onAutocompleteResultChanged.bind(this)),
            this.getSearchboxCallbackRouter()
                .onContextualInputStatusChanged.addListener(
                    this.onContextualInputStatusChanged.bind(this)),
            this.getSearchboxCallbackRouter().onTabStripChanged.addListener(
                () => this.refreshTabSuggestions(/*forceRefresh=*/ true)),
            this.getSearchboxCallbackRouter().addFileContext.addListener(
                this.addFileContextFromBrowser.bind(this)),
            this.getSearchboxCallbackRouter().onInputStateChanged.addListener(
                this.onInputStateChanged.bind(this)),
            this.getSearchboxCallbackRouter()
                .setAimThreadRestoredTabs.addListener(
                    this.setAimThreadRestoredTabs.bind(this)),
          ];

          // <if expr="not is_android">
          const listenerId =
              ComposeboxProxyImpl.getInstance().observeSmartTabSharingActive(
                  (active: boolean) => {
                    this.smartTabSharingUpdateGeneration_++;
                    this.smartTabSharingActive = active;
                    if (this.smartTabSharingVisible && !active) {
                      this.onSmartTabSharingDeactivated();
                    }
                  });
          this.searchboxListenerIds.push(listenerId);
          // </if>

          this.getSearchboxHandler().notifySessionStarted();

          this.eventTracker.add(this, 'match-pre-accept', (e: Event) => {
            this.onMatchPreAccept_(
                e as CustomEvent<{match: AutocompleteMatch}>);
          });

          this.initializeInitialState_();

          if (this.hasUpdated) {
            this.setupInputListener_();
          }

          // For "next" searchboxes (Realbox Next, Omnibox Next, etc.), the zps
          // autocomplete query is triggered after the state has been
          // initialized.
          if (this.queryZpsOnLoad && !this.searchboxNextEnabled) {
            this.queryAutocomplete(/* clearMatches= */ false);
          }
        }

        // Applies an async `getInputState()` pull only for initial load and
        // lazy uninitialized fetches. Prefer `onInputStateChanged` pushes for
        // ongoing state updates so callers do not race across Mojo pipes.
        // TODO(crbug.com/599508044): Remove the `getInputState()` pull path
        // and this helper once WebUI embedders and reconnect flows are
        // push-only over `onInputStateChanged`.
        private applyPulledInputState_(
            state: InputState, inputStateVersion: number, pullId: number) {
          if (inputStateVersion !== this.inputStateVersion_ ||
              pullId <= this.lastAppliedInputStatePullId_) {
            return;
          }
          this.lastAppliedInputStatePullId_ = pullId;
          // Ignore an empty default fallback (returned when no InputStateModel
          // exists yet) so `this.inputState === null` keeps meaning
          // "uninitialized" for tool-switch focus/autocomplete, lazy
          // re-fetches, and pending menu opens.
          if (!isUnpopulatedInputState(state)) {
            this.inputState = state;
          }
        }

        private async initializeInitialState_() {
          const inputStateVersion = this.inputStateVersion_;
          const pullId = ++this.nextInputStatePullId_;
          const inputStateResponse =
              await this.getSearchboxHandler().getInputState();
          if (!this.isConnected || !inputStateResponse) {
            return;
          }
          this.applyPulledInputState_(
              inputStateResponse.state, inputStateVersion, pullId);
        }

        override disconnectedCallback() {
          super.disconnectedCallback();

          this.connectionGeneration_++;
          this.inputStateVersion_++;
          this.lastAppliedInputStatePullId_ = 0;
          this.preserveModelForState_ = null;
          this.getSearchboxHandler().notifySessionAbandoned();

          for (const id of this.searchboxListenerIds) {
            assert(this.getSearchboxCallbackRouter().removeListener(id));
          }
          this.searchboxListenerIds = [];
          this.eventTracker.removeAll();
        }

        private setupInputListener_() {
          const inputElem = this.getInputElement()?.inputElement;
          if (inputElem) {
            this.eventTracker.add(inputElem, 'input', () => {
              this.submitEnabled = this.computeSubmitEnabled();
            });
            // The following two event handlers are to re-enable the inputState
            // update after the submission of a query when
            // submitting is true.
            // This occurs when the user quickly cancels the navigation and
            // starts interacting with the input element again.
            this.eventTracker.add(inputElem, 'mousedown', () => {
              this.submitting = false;
            });
            this.eventTracker.add(inputElem, 'keydown', () => {
              this.submitting = false;
            });
          }
        }

        computeVoiceSearchCoherenceEnabled(): boolean {
          return loadTimeData.getBoolean(
              'voiceSearchCoherenceComposeboxesEnabled');
        }

        override willUpdate(changedProperties: PropertyValues<this>) {
          super.willUpdate(changedProperties);

          const changedPrivateProperties =
              changedProperties as Map<PropertyKey, unknown>;

          // Recompute before anything below reads it. This is unconditional
          // rather than gated on `attachedContext` changing because the map is
          // sometimes mutated in place, and because recomputing is what makes
          // the flag self-correcting.
          this.fileUploadsComplete = this.computeFileUploadsComplete();

          // <if expr="not is_android">
          if (changedPrivateProperties.has('smartTabSharingVisible')) {
            if (this.smartTabSharingVisible) {
              const generation = ++this.smartTabSharingUpdateGeneration_;
              ComposeboxProxyImpl.getInstance().getSmartTabSharingActive().then(
                  ({active}) => {
                    if (generation === this.smartTabSharingUpdateGeneration_) {
                      this.smartTabSharingActive = active;
                    }
                  });
            } else {
              this.smartTabSharingUpdateGeneration_++;
              this.smartTabSharingActive = false;
            }
          }
          if (this.hasUpdated &&
              changedPrivateProperties.has('smartTabSharingActive') &&
              changedPrivateProperties.get('smartTabSharingActive') !==
                  this.smartTabSharingActive) {
            this.clearContextForSmartTabSharingActive();
          }
          // </if>
          if (changedPrivateProperties.has('selectedMatchIndex')) {
            this.syncInputToSelectedMatch_();
          }

          // When the result initially gets set check if dropdown should show.
          if (changedPrivateProperties.has('input') ||
              changedPrivateProperties.has('result') ||
              changedPrivateProperties.has('attachedContext') ||
              changedPrivateProperties.has('errorMessage') ||
              changedPrivateProperties.has('smartTabSharingActive')) {
            this.showFileCarousel = this.tabFaviconChipsToCoinsEnabled ?
                this.getFilteredCarouselFiles().length > 0 :
                this.attachedContext.size > 0;
            this.showDropdown = this.computeShowDropdown();
          }

          if (changedPrivateProperties.has('input') ||
              changedPrivateProperties.has('selectedMatchIndex') ||
              changedPrivateProperties.has('inputState') ||
              changedPrivateProperties.has('isFollowupQuery') ||
              changedPrivateProperties.has('attachedContext') ||
              changedPrivateProperties.has('submitEnabled') ||
              changedPrivateProperties.has('fileUploadsComplete')) {
            this.submitEnabled = this.computeSubmitEnabled();
            // Note the upload button is intentionally not gated on
            // `fileUploadsComplete`: more context can be attached while earlier
            // uploads are still in flight. Only submission waits on them.
            // `canSubmitFilesAndInput` checks if there is a valid query rather
            // than if submit is enabled, as `submitEnabled` only defines if the
            // submit button should be shown rather than its actual active
            // state.
            this.canSubmitFilesAndInput =
                this.hasValidQuery() && this.fileUploadsComplete;
          }

          // Hold `willFulfillInAim` steady while `submitting` (so clearing
          // inputs on submit or entering AI Mode on SEND does not flash the UI
          // before navigation), and reconcile once `submitting` clears.
          if ((changedPrivateProperties.has('inputState') ||
               changedPrivateProperties.has('submitting')) &&
              !this.submitting && this.inputState) {
            this.willFulfillInAim = this.inputState.willFulfillInAim;
          }

          if (changedPrivateProperties.has('inputState')) {
            this.hasAllowedInputs = hasAllowedInputs(this.inputState);
            this.inToolMode = !!this.inputState &&
                this.inputState.activeTool !== ToolMode.kUnspecified;
          }

          if (changedPrivateProperties.has('attachedContext') ||
              changedPrivateProperties.has('inputState') ||
              changedPrivateProperties.has('inputState.activeTool')) {
            // Non-default Suggest Inventory should not be shown when context
            // or tools are present.
            if (this.hasContent()) {
              this.suggestInventory = null;
            }
          }

          if (changedPrivateProperties.has('attachedContext') ||
              changedPrivateProperties.has('inputState') ||
              changedPrivateProperties.has('inputState.activeTool') ||
              changedPrivateProperties.has('willFulfillInAim')) {
            this.updateInputPlaceholder();
          }

          if (changedProperties.has('inVoiceSearchMode') &&
              !this.inVoiceSearchMode) {
            this.isVoicePermissionPromptOpen = false;
          }
          // Listening is true if there is no error, no permission prompt, and
          // voice search is open.
          if (changedProperties.has('inVoiceSearchMode') ||
              changedProperties.has('hasVoiceSearchError') ||
              changedProperties.has('isVoicePermissionPromptOpen')) {
            this.isListening = this.inVoiceSearchMode &&
                !this.hasVoiceSearchError && !this.isVoicePermissionPromptOpen;
          }

          if (!this.hasUpdated) {
            this.voiceSearchCoherenceEnabled =
                this.computeVoiceSearchCoherenceEnabled();
          }
        }

        override firstUpdated(changedProperties: PropertyValues<this>) {
          super.firstUpdated(changedProperties);
          this.setupInputListener_();
        }

        override updated(changedProperties: PropertyValues<this>) {
          super.updated(changedProperties);

          if (changedProperties.has('inputState')) {
            const oldInputState =
                changedProperties.get('inputState') as InputState | undefined;
            if (oldInputState &&
                this.inputState?.activeTool !== oldInputState.activeTool &&
                !this.submitting) {
              this.focusInput();
              this.queryAutocomplete(/* clearMatches= */ true);
            }
          }

          const changedPrivateProperties =
              changedProperties as Map<PropertyKey, unknown>;
          if (this.shouldResetInputHeightOnUpdate_) {
            this.shouldResetInputHeightOnUpdate_ = false;
            this.getInputElement().resetHeight();
          }
          if (this.shouldUnselectDropdownOnUpdate_) {
            this.shouldUnselectDropdownOnUpdate_ = false;
            this.getDropdownElement().unselect();
          }
          if (changedPrivateProperties.has('showDropdown') &&
              !this.showDropdown && this.selectedMatchIndex >= 0 &&
              (this.selectedMatchIndex !== 0 ||
               !this.selectedMatch?.allowedToBeDefaultMatch)) {
            if (this.result?.matches[0]?.allowedToBeDefaultMatch) {
              this.selectFirstMatch();
            } else {
              this.getDropdownElement().unselect();
            }
          }
          if (changedPrivateProperties.has('smartComposeInlineHint')) {
            if (this.smartComposeAnnounceTimeout_ !== null) {
              clearTimeout(this.smartComposeAnnounceTimeout_);
              this.smartComposeAnnounceTimeout_ = null;
            }
            if (this.smartComposeInlineHint) {
              this.smartComposeAnnounceTimeout_ = setTimeout(() => {
                this.smartComposeAnnounceTimeout_ = null;
                if (this.smartComposeInlineHint) {
                  const announcer = getAnnouncerInstance(
                      this.closest('dialog') || document.body);
                  announcer.announce(
                      this.smartComposeInlineHint + ', ' +
                      this.i18n('composeboxSmartComposeTitle'));
                }
              }, 1000);
            }
          }
          if (changedPrivateProperties.has('state')) {
            const preserveModel =
                !!this.state && this.state === this.preserveModelForState_;
            this.preserveModelForState_ = null;
            if (this.state) {
              this.applyState_(this.state, preserveModel);
            }
          }
          if (this.pendingAimEntryFocus_ &&
              changedProperties.get('willFulfillInAim') === false &&
              this.willFulfillInAim && !this.submitting) {
            this.pendingAimEntryFocus_ = false;
            void this.focusInputAfterRender_();
          }
        }

        get keepMenuOpenOnTabSelect(): boolean {
          return false;
        }

        get files(): Map<UnguessableToken, ComposeboxFile> {
          return this.attachedContext;
        }

        set files(value: Map<UnguessableToken, ComposeboxFile>) {
          this.attachedContext = value;
        }

        /**
         * The attached context whose uploads have not finished yet. This is a
         * read-only view over `attachedContext` rather than a set that upload
         * callbacks add to and remove from, so it cannot hold tokens for files
         * that are gone or already done.
         */
        get pendingUploads(): Set<UnguessableToken> {
          const pending = new Set<UnguessableToken>();
          for (const [uuid, file] of this.attachedContext) {
            if (!isContextUploadStatusTerminal(file.status)) {
              pending.add(uuid);
            }
          }
          return pending;
        }

        get inputModel(): ComposeboxInputModel {
          return new ComposeboxInputModel({
            attachedContext: this.attachedContext,
            smartTabSharingActive: this.smartTabSharingActive,
            tabFaviconChipsToCoinsEnabled: this.tabFaviconChipsToCoinsEnabled,
            input: this.input,
            selectedMatchIndex: this.selectedMatchIndex,
            hasResult: !!this.result,
            activeTool: this.inputState?.activeTool,
          });
        }

        // =====================================================================
        // Embedder-provided methods for DOM and Mojo access
        // =====================================================================

        getInputElement(): ComposeboxInputElement {
          assertNotReached();
        }

        getDropdownElement(): ComposeboxDropdownElement {
          assertNotReached();
        }

        getActiveElement(): Element|null {
          assertNotReached();
        }

        getPageHandler(): PageHandlerRemote {
          assertNotReached();
        }

        getSearchboxCallbackRouter(): SearchboxPageCallbackRouter {
          assertNotReached();
        }

        getSearchboxHandler(): SearchboxPageHandlerRemote {
          assertNotReached();
        }

        getContextEntrypointElement(): ContextualEntrypointButtonElement|
            ContextualEntrypointAndMenuElement|null {
          assertNotReached();
        }

        getLensButtonElement(): HTMLElement|null {
          return null;
        }

        getFileInputsElement(): ComposeboxFileInputsElement|null {
          return null;
        }

        shouldHandleSuggestionFuseboxActions(): boolean {
          return false;
        }

        // Embedders return true to keep a delayed tab unsubmittable until the
        // backend's snapshot exists (`kProcessing`), see crbug.com/552185361.
        shouldWaitForDelayedTabContext(): boolean {
          return false;
        }

        // Synchronous submit guard; `canSubmitFilesAndInput` lags a render
        // cycle and is not consulted on suggestion clicks at all.
        private hasPendingDelayedTabContext_(): boolean {
          return this.shouldWaitForDelayedTabContext() &&
              (this.pendingDelayedTabRequests_.size > 0 ||
               Array.from(this.pendingUploads)
                   .some(
                       token => this.attachedContext.get(token)?.delayUpload));
        }

        private resetDelayedTabContextRequests_() {
          this.pendingDelayedTabRequests_.clear();
          this.requestUpdate();
        }

        // =====================================================================
        // Common event handlers
        // =====================================================================

        // Used in composeboxes that specifically render the voice search
        // component internally instead of at the parent level.
        // Example: NTP composebox, omnibox popup, contextual tasks.
        // Examples of embedders that render voice search at the app level
        // rather than inside composebox: Omnibox Everywhere.
        // Receives events from the inner voice search component.
        onVoicePermissionChanged(e: CustomEvent<VoicePermissionPromptState>) {
          e.preventDefault();
          const voiceSearchElement =
              this.shadowRoot.querySelector<ComposeboxVoiceSearchElement>(
                  '#voiceSearch');
          const audioAnimation =
              this.shadowRoot.querySelector<SearchAnimatedGlowElement>(
                  '#animatedSearchElement');

          this.isVoicePermissionPromptOpen = e.detail.isOpened;
          if (e.detail.isOpened) {
            // Update composebox height/width defaults to be larger
            // for permission prompt showing.
            if (voiceSearchElement) {
              voiceSearchElement.classList.add(PERMISSION_PROMPT_CSS_CLASS);
              if (e.detail.height > 0 && e.detail.width > 0) {
                voiceSearchElement.style.setProperty(
                    '--cr_composebox_minimum_height', `${e.detail.height}px`);
                voiceSearchElement.style.setProperty(
                    '--cr_composebox_minimum_width', `${e.detail.width}px`);
              }
            }

            // Fire a resize event for the composebox if the permission prompt
            // has a height and width. This acts as the non-default height and
            // width of the composebox, otherwise the default width/height
            // above are used.
            if (e.detail.height > 0 && e.detail.width > 0) {
              this.fire('voice-permission-prompt-changed', e.detail);
            }

            // Hide the audio wave animation.
            if (audioAnimation) {
              audioAnimation.classList.add(PERMISSION_PROMPT_CSS_CLASS);
            }
          } else {
            this.fire('voice-permission-prompt-changed', e.detail);
            this.clearVoicePermissionPromptDom_();
          }
        }

        private clearVoicePermissionPromptDom_() {
          const voiceSearchElement =
              this.shadowRoot.querySelector<ComposeboxVoiceSearchElement>(
                  '#voiceSearch');
          const audioAnimation =
              this.shadowRoot.querySelector<SearchAnimatedGlowElement>(
                  '#animatedSearchElement');

          if (audioAnimation) {
            audioAnimation.classList.remove(PERMISSION_PROMPT_CSS_CLASS);
          }

          if (voiceSearchElement) {
            voiceSearchElement.classList.remove(PERMISSION_PROMPT_CSS_CLASS);
            voiceSearchElement.style.removeProperty(
                '--cr_composebox_minimum_height');
            voiceSearchElement.style.removeProperty(
                '--cr_composebox_minimum_width');
          }
        }

        private clearVoicePermissionPromptState_() {
          this.clearVoicePermissionPromptDom_();
          const voiceSearchElement =
              this.shadowRoot.querySelector<ComposeboxVoiceSearchElement>(
                  '#voiceSearch');
          if (voiceSearchElement) {
            voiceSearchElement.isPermissionPromptOpen = false;
          }
          if (this.isVoicePermissionPromptOpen) {
            this.isVoicePermissionPromptOpen = false;
            this.fire('voice-permission-prompt-changed', {
              isOpened: false,
              height: 0,
              width: 0,
            });
          }
        }

        // This function is called when backend starts a file upload flow,
        // whether through `addFileFromAttachment_`,
        // `addFileContextFromBrowser`, etc. This contrasts with the workflows
        // where the frontend starts a file upload flow
        // (`addFileContext`).
        onFileContextAdded(file: ComposeboxFile) {
          const newAttachedContext = new Map(this.attachedContext);
          newAttachedContext.set(file.uuid, file);
          this.attachedContext = newAttachedContext;
          // Whether this file blocks submission follows from `file.status`;
          // see `computeFileUploadsComplete()`.
        }

        addFileContextForTesting(file: ComposeboxFile) {
          this.onFileContextAdded(file);
        }

        onTranscriptUpdate(e: CustomEvent<string>) {
          this.transcript = e.detail;
        }

        onSpeechReceived() {
          this.receivedSpeech = true;
        }

        onDismissErrorScrim() {
          this.errorMessage = '';
        }

        onSelectedMatchIndexChanged(e: CustomEvent<{value: number}>) {
          this.selectedMatchIndex = e.detail.value;
          this.selectedMatch =
              this.result?.matches[this.selectedMatchIndex] || null;
        }

        private onMatchPreAccept_(e: CustomEvent<{match: AutocompleteMatch}>) {
          if (!this.maybeHandleSuggestionFuseboxAction_(e.detail.match, e) &&
              this.hasPendingDelayedTabContext_()) {
            e.preventDefault();
          }
        }

        onMatchClick(e: CustomEvent<{
          ctrlKey: boolean,
          metaKey: boolean,
          shiftKey: boolean,
        }>) {
          // Perform submission cleanup (clearing autocomplete matches and
          // resetting transient input state) to ensure the composebox is left
          // in a clean state.
          this.submitCleanup();
          // We only close the composebox when opening in a new tab because
          // doing so in the current tab causes a visual jitter where the
          // composebox closes before the new results page finishes loading.
          if (e && e.detail &&
              (e.detail.ctrlKey || e.detail.metaKey || e.detail.shiftKey)) {
            this.closeComposebox(/* afterSubmit= */ true);
          }
        }

        /**
         * @param e Event containing index of the match that received focus.
         */
        onMatchFocusin(e: CustomEvent<{index: number}>) {
          // Select the match that received focus.
          this.getDropdownElement().selectIndex(e.detail.index);
        }

        onInputStateChanged(inputState: InputState) {
          this.inputStateVersion_++;
          this.inputState = inputState;

          const allowedTypes = this.inputState.allowedInputTypes;
          for (const [uuid, file] of this.attachedContext) {
            if (!allowedTypes.includes(file.inputType)) {
              this.deleteFile(uuid);
            }
          }

          if (this.tabSuggestionsState === TabSuggestionsState.LOADED) {
            this.refreshTabSuggestions(/*forceRefresh=*/ true);
          }
        }

        setAimThreadRestoredTabs(tabs: TabInfo[]) {
          this.aimThreadRestoredTabs = tabs;
          this.refreshTabSuggestions(/*forceRefresh=*/ true);
          this.requestUpdate();
        }

        onAutocompleteResultChanged(result: AutocompleteResult) {
          if (this.submitting) {
            return;
          }
          if (result.queryId !== this.activeQueryId) {
            return;
          }

          this.maybeCarryOverPreviousMatches(result);
          this.result = result;

          const hasMatches = this.result.matches.length > 0;
          const firstMatch = hasMatches ? this.result.matches[0] : null;
          // Zero suggest matches are not allowed to be default. Therefore, this
          // makes sure zero suggest results aren't focused when they are
          // returned.
          if (firstMatch && firstMatch.allowedToBeDefaultMatch) {
            this.selectFirstMatch();
          } else if (
              this.input.trim() && hasMatches && this.selectedMatchIndex >= 0 &&
              this.selectedMatchIndex < this.result.matches.length) {
            // Restore the selection and update the input. Don't restore when
            // the user deletes all their input and autocomplete is queried or
            // else the empty input will change to the value of the first
            // result.
            this.getDropdownElement().selectIndex(this.selectedMatchIndex);

            // Set the selected match since the `selectedMatchIndex` does not
            // change (and therefore `selectedMatch` does not get updated since
            // `onSelectedMatchIndexChanged_` is not called).
            const selectedMatch = this.result.matches[this.selectedMatchIndex];
            assert(selectedMatch);
            this.selectedMatch = selectedMatch;
            if (this.shouldPreviewMatchInInput_(
                    this.selectedMatch, this.selectedMatchIndex)) {
              this.input = this.selectedMatch.fillIntoEdit;
            }
          } else {
            this.getDropdownElement().unselect();
          }

          // Smart compose hints should only be updated from the async response.
          // This prevents the hint flicker from an empty smart compose response
          // in the synchronous pass.
          if (this.haveReceivedSynchronousAutocompleteResponse) {
            // Populate the smart compose suggestion.
            const nextHint = this.result.smartComposeInlineHint?.trim() ?
                this.result.smartComposeInlineHint :
                '';
            if (this.smartComposeInlineHint !== nextHint) {
              this.smartComposeInlineHint = nextHint;
            }

            // Smart compose stats are incremented on every response from the
            // server.
            if (this.smartComposeInlineHint) {
              this.smartComposeStats.shownCount++;
              this.smartComposeStats.shownLength +=
                  this.smartComposeInlineHint.length;
            }
          }

          this.haveReceivedSynchronousAutocompleteResponse = true;
        }

        // TODO(crbug.com/460888279): This is a temporary, merge safe fix.
        // Ideally, the ACController is not sending multiple responses for a
        // single query, especially when the matches is empty. Remove this logic
        // once a long term fix is found.
        // Note: Carry-over is skipped in tool mode because tool mode does not
        // support typed suggestions right now. If tool mode ever supports typed
        // suggestions, `this.inToolMode` must be removed below.
        maybeCarryOverPreviousMatches(result: AutocompleteResult) {
          if (!this.composeboxNoFlickerSuggestionsFix ||
              !this.showTypedSuggest || this.inToolMode ||
              this.haveReceivedSynchronousAutocompleteResponse) {
            return;
          }
          // The first autocomplete response for ZPS contains no matches, since
          // composebox doesn't support ZPS from local providers (ex. history
          // suggestion). Similarly, since composebox doesn't support local
          // providers, typed suggest first response returns a single verbatim
          // match, which doesn't show in the dropdown. To prevent closing the
          // dropdown before the actual response from the suggest server is
          // received, add the previous non-verbatim matches to this first
          // response.
          if (this.result && this.result.matches.length > 0 &&
              result.matches.length <= 1) {
            const carriedOverMatches = this.result.matches.filter(
                match => match.type !== 'search-what-you-typed');
            if (carriedOverMatches.length > 0) {
              result.matches.push(...carriedOverMatches);
              result.suggestionGroupsMap = {
                ...this.result.suggestionGroupsMap,
                ...result.suggestionGroupsMap,
              };
            }
          }
        }

        onContextualInputStatusChanged(
            token: UnguessableToken, status: ContextUploadStatus,
            errorType: ContextUploadErrorType|null) {
          // Statuses arrive on the page pipe, which is not ordered with the
          // `addTabContext` response or `addSearchContext` attachment handoff.
          const existing = this.attachedContext.get(token);
          if (!existing) {
            if (isContextUploadStatusTerminal(status) ||
                !this.earlyTerminalUploads.has(token)) {
              this.earlyTerminalUploads.set(token, status);
            }
            return;
          }
          if (existing.delayUpload && !isContextUploadStatusTerminal(status)) {
            if (status === ContextUploadStatus.kProcessing) {
              // Nothing is uploading before submit, so the snapshot being
              // ready is the terminal state for a delayed tab here.
              if (this.shouldWaitForDelayedTabContext()) {
                this.updateFileStatus(
                    token, ContextUploadStatus.kUploadSuccessful, null);
              }
              this.queryAutocomplete(/* clearMatches= */ true);
            }
            return;
          }
          // If error message is updated, then the returned file is stale and
          // removed from carousel. File is removed from carousel on
          // `kUploadReplaced` as well despite no error message being returned
          // (special case). Else, `file` below is updated to its most recent
          // state, and `errorMessage` is null.
          const {file, errorMessage} =
              this.updateFileStatus(token, status, errorType);
          // `updateFileStatus()` above either wrote `status` onto the file in
          // `attachedContext` or dropped the file from it, which is all that
          // `pendingUploads` and `fileUploadsComplete` are derived from. No
          // separate upload bookkeeping is needed below.
          if (errorMessage) {  // `file` value is definitely stale.
            this.errorMessage = errorMessage;
            // Clear autocomplete matches and refresh zero state suggestions if
            // there are no attached files and no user input after a file upload
            // error.
            this.getSearchboxHandler().deleteContext(
                token, /*fromAutoSuggestedChip=*/ false);
            if (this.attachedContext.size === 0 && !this.input.trim()) {
              this.queryAutocomplete(/* clearMatches= */ true);
            }
          } else if (file) {
            // Treat `kUploadReplaced` like an error upload state
            // (like `kUploadFailed`. `kValidationFailed`,
            // `kUploadExpired`), just without setting `errorMessage`.
            // This means for `kUploadReplaced`, we do not fetch suggestions,
            // etc.
            if (file.status === ContextUploadStatus.kUploadReplaced) {
              return;
            } else if (file.status === ContextUploadStatus.kUploadSuccessful) {
              const announcer = getAnnouncerInstance();
              announcer.announce(this.i18n('composeboxFileUploadCompleteText'));
            }

            // Fetch contextual suggestions for processingSuggestSignalsReady
            // non-images:
            if (status === ContextUploadStatus.kProcessingSuggestSignalsReady &&
                this.showZps && !file.type.includes('image')) {
              // Query autocomplete to get contextual suggestions for files.
              this.queryAutocomplete(/* clearMatches= */ true);
            }
            // For image files:
            if (status === ContextUploadStatus.kProcessingSuggestSignalsReady &&
                file.type.includes('image')) {
              if (this.enableImageContextualSuggestions) {
                // Query autocomplete to get contextual suggestions for files.
                this.queryAutocomplete(/* clearMatches= */ true);
              } else {
                this.showDropdown = false;
              }
            }
          }
        }

        onInputInput(_e: CustomEvent<Event>) {
          // Clear suggestInventory when the user edits query.
          this.suggestInventory = null;
          const newInput = this.getInputElement().input;
          if (this.smartComposeEnabled && this.smartComposeInlineHint) {
            if (newInput === this.input + this.smartComposeInlineHint[0]) {
              this.smartComposeInlineHint =
                  this.smartComposeInlineHint.substring(1);
            } else if (newInput !== this.input) {
              this.smartComposeInlineHint = '';
            }
          }
          this.input = newInput;

          // `clearMatches` is true if input is empty stop any in progress
          // providers before requerying for on-focus (zero-suggest) inputs. The
          // searchbox doesn't allow zero-suggest requests to be made while the
          // ACController is not done.
          if (this.composeboxNoFlickerSuggestionsFix) {
            // If the composebox no flickering fix is enabled, stop the
            // ACController from querying for suggestions when the input is
            // empty, but don't clear the matches so the dropdown doesn't close.
            if (this.input === '') {
              this.getSearchboxHandler().stopAutocomplete(
                  /*clearResult=*/ true);
            }
            this.queryAutocomplete(/* clearMatches= */ false);
          } else {
            this.queryAutocomplete(/* clearMatches= */ this.input === '');
          }
        }

        onClearSmartCompose() {
          this.smartComposeInlineHint = '';
        }

        onInputFocusin() {
          if (this.submitting) {
            return;
          }
          // if there's a last queried input, it's guaranteed that at least
          // the verbatim match will exist.
          if (this.lastQueriedInput) {
            this.selectFirstMatch();
          }
        }

        onRecordingStopped(e: CustomEvent<string>) {
          const newTranscript = e.detail;
          if (newTranscript && newTranscript.trim().length > 0) {
            this.input = newTranscript;
            this.queryAutocomplete(/* clearMatches= */ false);
          }
          this.voiceSearchEndCleanup();
        }

        isFocusInInput(): boolean {
          return this.getActiveElement() === this.getInputElement();
        }

        finalizeMatchSelection(e: KeyboardEvent) {
          this.smartComposeInlineHint = '';
          e.preventDefault();
          if (this.getActiveElement() === this.getDropdownElement()) {
            this.getDropdownElement().focusSelected();
          }
        }

        protected handleArrowKey_(e: KeyboardEvent) {
          if (!this.dropdownNeeded) {
            return;
          }
          if (this.isFocusInInput() && !this.showDropdown) {
            return;
          }
          if (!this.hasMatches() || hasKeyModifiers(e)) {
            return;
          }

          if (e.key === 'ArrowDown') {
            this.getDropdownElement().selectNext();
          } else if (e.key === 'ArrowUp') {
            this.getDropdownElement().selectPrevious();
          }
          this.finalizeMatchSelection(e);
        }

        protected handleTab_(e: KeyboardEvent) {
          if (this.isFocusInInput()) {
            // If focus leaves the input, unselect the first match.
            if (e.shiftKey) {
              this.getDropdownElement().unselect();
            } else if (
                this.smartComposeEnabled && this.smartComposeInlineHint) {
              this.smartComposeStats.acceptedCount++;
              this.smartComposeStats.charactersAccepted +=
                  this.smartComposeInlineHint.length;
              this.input = this.input + this.smartComposeInlineHint;
              this.smartComposeInlineHint = '';
              e.preventDefault();
              this.queryAutocomplete(
                  /* clearMatches= */ false, InputMethod.kSmartCompose);
            }
            return;
          }

          if (!this.hasMatches() || !this.dropdownNeeded) {
            return;
          }

          this.getDropdownElement().unselectOnTabExit(e);
        }

        protected handleEnter_(e: KeyboardEvent) {
          if (this.getActiveElement() === this.getDropdownElement() ||
              !e.shiftKey) {
            e.preventDefault();
            if (this.selectedMatchIndex >= 0) {
              assert(this.result);
              const match = this.result.matches[this.selectedMatchIndex];
              assert(match);
              if (this.maybeHandleSuggestionFuseboxAction_(match)) {
                return;
              }
            }
            if (this.canSubmitFilesAndInput) {
              this.submitQuery(e);
            }
          }
        }

        protected handleEscape_(e: KeyboardEvent) {
          this.handleEscapeKeyLogic();
          e.stopPropagation();
          e.preventDefault();
        }

        protected handlePageNavigation_(e: KeyboardEvent) {
          if (this.shouldHideDropdown() || !this.hasMatches() ||
              hasKeyModifiers(e)) {
            return;
          }

          if (e.key === 'PageUp') {
            this.selectFirstMatch();
          } else {
            this.getDropdownElement().selectLast();
          }
          this.finalizeMatchSelection(e);
        }

        onKeydown(e: KeyboardEvent) {
          if (e.isComposing) {
            return;
          }
          switch (e.key) {
            case 'ArrowDown':
            case 'ArrowUp':
              this.handleArrowKey_(e);
              break;
            case 'Enter':
              this.handleEnter_(e);
              break;
            case 'Escape':
              this.handleEscape_(e);
              break;
            case 'Tab':
              this.handleTab_(e);
              break;
            case 'PageUp':
            case 'PageDown':
              this.handlePageNavigation_(e);
              break;
            default:
              break;
          }
        }

        private getDefaultComposePlaceholder_(): string {
          if (!this.willFulfillInAim) {
            return loadTimeData.valueExists('searchboxSrpComposePlaceholder') ?
                loadTimeData.getString('searchboxSrpComposePlaceholder') :
                loadTimeData.getString('searchboxComposePlaceholder');
          }
          return this.inputState?.hintText ||
              loadTimeData.getString('searchboxComposePlaceholder');
        }

        updateInputPlaceholder() {
          if (this.fuseboxChipHint_ !== null) {
            this.inputPlaceholder = this.fuseboxChipHint_;
            return;
          }
          const inputState = this.inputState;
          if (inputState) {
            if (inputState.activeTool !== ToolMode.kUnspecified) {
              const config = inputState.toolConfigs.find(
                  c => c.tool === inputState.activeTool);
              if (config?.hintText) {
                this.inputPlaceholder = config.hintText;
                return;
              }
              if (inputState.activeTool === ToolMode.kDeepSearch) {
                this.inputPlaceholder =
                    loadTimeData.getString('composeDeepSearchPlaceholder');
                return;
              }
              if (inputState.activeTool === ToolMode.kImageGen) {
                this.inputPlaceholder =
                    loadTimeData.getString('composeCreateImagePlaceholder');
                return;
              }
            }

            if (inputState.activeModel !== ModelMode.kUnspecified) {
              const config = inputState.modelConfigs.find(
                  c => c.model === inputState.activeModel);
              if (config?.hintText) {
                this.inputPlaceholder = config.hintText;
                return;
              }
            }
          }
          this.inputPlaceholder = this.getDefaultComposePlaceholder_();
        }

        isTogglingOff(tool: number): boolean {
          return this.inputState?.activeTool === tool;
        }

        onToolClick(e: CustomEvent<{toolMode: number}>) {
          if (!this.isTogglingOff(e.detail.toolMode)) {
            recordToolModeSelection(
                e.detail.toolMode, this.composeboxSource, 'AimPopup');
          }
          this.handleToolClick(e.detail.toolMode);
        }

        handleToolClick(tool: number, allowToggleOff: boolean = true) {
          const isTogglingOff = allowToggleOff && this.isTogglingOff(tool);

          const newToolMode = isTogglingOff ? ToolMode.kUnspecified : tool;

          if (isTogglingOff) {
            const metricName =
                `ContextualSearch.UserAction.InputStateDeletion.${
                    this.composeboxSource}`;
            recordEnumerationValue(
                metricName, ContextualSearchInputStateDeletionType.TOOL,
                ContextualSearchInputStateDeletionType.MAX_VALUE + 1);

            const userActionName =
                `ContextualSearch.UserAction.InputStateDeletion.Tool.${
                    this.composeboxSource}`;
            recordUserAction(userActionName);
          } else {
            this.getSearchboxHandler().recordToolSelectionAction(newToolMode);
          }
          this.handleToolModeUpdate(newToolMode);
        }
        handleToolModeUpdate(newTool: number, isSetByAim: boolean = false) {
          // If it is canvas added/removed, browser process will notify
          // AIM webpage (client side) so it can respond to these changes.
          // Server is not notified of these changes; side effects are local.
          this.getSearchboxHandler().setActiveToolMode(newTool, isSetByAim);

          this.updateInputPlaceholder();
        }

        onModelClick(e: CustomEvent<{model: number}>) {
          recordModelModeSelection(
              e.detail.model, this.composeboxSource, 'AimPopup');
          const isEnteringAim = !this.willFulfillInAim &&
              e.detail.model !== ModelMode.kUnspecified;
          this.selectModelMode(e.detail.model);
          if (isEnteringAim && !this.submitting &&
              (this.showZps || !!this.input)) {
            this.queryAutocomplete(/* clearMatches= */ true);
          }
        }

        // Records and applies a tool the user selected.
        selectToolMode(tool: number) {
          this.getSearchboxHandler().recordToolSelectionAction(tool);
          this.handleToolModeUpdate(tool);
        }

        // Records and applies a model the user selected.
        selectModelMode(model: number) {
          this.getSearchboxHandler().recordModelSelectionAction(model);
          this.getSearchboxHandler().setActiveModelMode(
              model, /*isSetByAim=*/ false);
          this.updateInputPlaceholder();
        }

        onContextMenuEntrypointClick(_e?: CustomEvent<{
          anchorRect?: {x: number, y: number, width: number, height: number},
        }>) {}

        onOpenImageUpload(_e?: Event) {
          recordContextualElementClickedMetric(
              this.composeboxSource, 'AimPopup', ContextType.IMAGE);
        }

        onOpenFileUpload(_e?: Event) {
          recordContextualElementClickedMetric(
              this.composeboxSource, 'AimPopup', ContextType.FILE);
        }

        async onOpenDriveUpload() {
          recordContextualElementClickedMetric(
              this.composeboxSource, 'AimPopup', ContextType.DRIVE);

          // Check if the user has accepted the Drive disclaimer. This handles
          // the edge case where a user sees the drive option in the menu, but
          // then revokes Drive permissions.
          const {status} =
              await this.getSearchboxHandler().getDriveDisclaimerStatus();
          // Abort only if the account is restricted/ineligible. If unconsented
          // (kNotAccepted), allow the click through so onDriveUploadClicked
          // can trigger the ConsentKit disclaimer onboarding dialog.
          if (status === DriveDisclaimerStatus.kRestricted) {
            return;
          }

          const {response} =
              await this.getSearchboxHandler().onDriveUploadClicked();
          this.addDriveUploads(response.files, response.error ?? undefined);
        }

        onSmartTabSharingActiveChanged(_e: CustomEvent<{active: boolean}>) {
          // <if expr="not is_android">
          const active = _e.detail.active;
          this.smartTabSharingUpdateGeneration_++;
          this.smartTabSharingActive = active;
          ComposeboxProxyImpl.getInstance().setSmartTabSharingActive(active);
          if (!active) {
            this.addedTabsIds = new Map();
          }
          this.resetRestoredTabs();
          this.clearContextForSmartTabSharingActive();
          // </if>
        }

        onSmartTabSharingDeactivated() {
          this.addedTabsIds = new Map();
          if (this.shouldResetRestoredTabs()) {
            this.resetRestoredTabs();
          }
        }

        clearContextForSmartTabSharingActive() {
          this.clearManualTabs();
        }

        clearManualTabs(excludedUuid?: UnguessableToken) {
          const fileMap = new Map(this.files);
          for (const [uuid, file] of fileMap.entries()) {
            if ((file.type === 'tab' || !!file.tabId) &&
                uuid !== excludedUuid) {
              this.deleteFile(uuid, /*fromUserAction=*/ false);
            }
          }
        }

        onContextMenuContainerMousedown(e: FocusEvent) {
          // Special treatment for the "Tall" layout variants where not clicking
          // on an inner element should be treated as clicking on a
          // non-focusable area.
          if (this.searchboxLayoutMode !== 'Compact' &&
              (e.target instanceof HTMLElement &&
               e.target.id === 'contextMenuContainer')) {
            e.preventDefault();
            e.stopPropagation();
          }
        }

        onContextMenuContainerClick(e: MouseEvent) {
          e.preventDefault();
          e.stopPropagation();

          // Ignore non-primary button clicks.
          if (e.button !== 0) {
            return;
          }

          if (this.searchboxLayoutMode !== 'Compact') {
            this.focusInput();
          }
        }

        async onDeleteTabContext(
            e: CustomEvent<{tabId: number, fromUserAction?: boolean}>) {
          const tabId = e.detail.tabId;
          const token = this.addedTabsIds.get(tabId);
          if (token) {
            this.deleteFile(token, e.detail.fromUserAction);
          } else {
            if (isValidTabId(tabId) &&
                this.tabSuggestions.some(t => t.tabId === tabId)) {
              this.getSearchboxHandler().deleteTabContext(tabId);
            }
          }

          this.aimThreadRestoredTabs =
              this.aimThreadRestoredTabs.filter(tab => tab.tabId !== tabId);

          await this.updateComplete;
          this.keepMenuOpenForMultiSelection();
        }

        async onAddTabContext(e: CustomEvent<{
          id: number,
          title: string,
          url: Url,
          delayUpload: boolean,
          origin: TabAttachmentSource,
          singleTabType?: SingleTabType,
        }>) {
          if (!this.browserTabContextAdded) {
            recordContextualElementClickedMetric(
                this.composeboxSource, 'AimPopup', ContextType.TAB);
            this.browserTabContextAdded = true;
          }
          await this.addTabContextHandleCallback({
            tabId: e.detail.id,
            title: e.detail.title,
            url: e.detail.url,
            delayUpload: e.detail.delayUpload,
            origin: e.detail.origin,
            singleTabType: e.detail.singleTabType,
          });
          await this.updateComplete;
          // Only keep menu open if it was from menu and not recent tab.
          if (e.detail.origin === TabAttachmentSource.kContextMenu) {
            this.keepMenuOpenForMultiSelection();
          }
        }

        onShareTabsFlyoutOpenChanged(e: CustomEvent<{open: boolean}>) {
          this.shareTabsFlyoutOpen = e.detail.open;
        }

        shouldShowSuggestionActivityLink(): boolean {
          // The link explains zero-suggest suggestions based on the user's
          // activity, so hide it as soon as the user starts typing.
          const showActivityLink = !this.input && this.result &&
              this.showDropdown && this.result.showAimActivityLink;
          return !!showActivityLink;
        }

        onLinkClicked(e: CustomEvent<{event: Event}>) {
          // Manually handle navigation to support WebView environments where
          // default link clicks may be ignored.
          e.detail.event.preventDefault();
          const href = (e.detail.event.currentTarget as HTMLAnchorElement).href;
          if (href) {
            this.getPageHandler().navigateUrl(href);
          }
        }

        async addTabContextHandleCallback(
            tabUpload: TabUpload,
            onBeforeUpdateFiles?: (attachment: ComposeboxFile) =>
                void): Promise<ComposeboxFile|null> {
          if (tabUpload.origin !== TabAttachmentSource.kAutoActive) {
            this.clearAutocompleteMatches();
          }
          const waitForSnapshot =
              tabUpload.delayUpload && this.shouldWaitForDelayedTabContext();
          const pendingRequest = waitForSnapshot ? {} : null;
          if (pendingRequest) {
            this.pendingDelayedTabRequests_.add(pendingRequest);
            this.requestUpdate();
          }
          try {
            const token = await this.getSearchboxHandler().addTabContext(
                tabUpload.tabId, tabUpload.delayUpload,
                tabUpload.origin ?? TabAttachmentSource.kOther);
            if (!token) {
              return null;
            }
            const snapshotReady = this.earlyTerminalUploads.get(token) ===
                ContextUploadStatus.kProcessing;
            if (snapshotReady) {
              this.earlyTerminalUploads.delete(token);
            }
            // The composebox was closed or cleared while the call was in
            // flight: drop the tab on both ends rather than resurrecting it.
            if (pendingRequest &&
                !this.pendingDelayedTabRequests_.has(pendingRequest)) {
              this.earlyTerminalUploads.delete(token);
              if (this.attachedContext.delete(token)) {
                this.attachedContext = new Map(this.attachedContext);
              }
              this.getSearchboxHandler().deleteContext(
                  token, /*fromAutoSuggestedChip=*/ false);
              return null;
            }
            // A terminal status may have arrived while this async
            // `addTabContext` call was in flight, before the token could be
            // mapped into `attachedContext`. Consume it here; note the
            // `delete()` must run even when the status is unused, so that it
            // is not left behind for a later tab that reuses the token.
            const cachedStatus = this.earlyTerminalUploads.get(token) ?? null;
            this.earlyTerminalUploads.delete(token);
            const earlyStatus = cachedStatus !== null &&
                    isContextUploadStatusTerminal(cachedStatus) ?
                cachedStatus :
                null;
            if (earlyStatus !== null &&
                earlyStatus !== ContextUploadStatus.kUploadSuccessful) {
              return null;
            }
            // A tab shows as in flight while its upload runs, or, for a
            // delayed tab on a waiting embedder, until its snapshot is ready.
            const uploadInFlight = earlyStatus === null &&
                (!tabUpload.delayUpload || (waitForSnapshot && !snapshotReady));
            const attachment = ComposeboxFile.createFromTab(
                token, tabUpload.tabId, tabUpload.title, tabUpload.url, {
                  supportsUnimodal: true,
                  origin: tabUpload.origin,
                  delayUpload: tabUpload.delayUpload,
                  singleTabType: tabUpload.singleTabType,
                  status: uploadInFlight ?
                      ContextUploadStatus.kUploadStarted :
                      ContextUploadStatus.kUploadSuccessful,
                });

            if (onBeforeUpdateFiles) {
              onBeforeUpdateFiles(attachment);
            }

            this.attachedContext = new Map([
              ...this.attachedContext.entries(),
              [attachment.uuid, attachment],
            ]);
            this.addedTabsIds = new Map([
              ...this.addedTabsIds.entries(),
              [tabUpload.tabId, attachment.uuid],
            ]);
            // The early `kProcessing` was skipped above with no file to
            // attach it to; fetch the contextual suggestions it would have.
            if (waitForSnapshot && snapshotReady && earlyStatus === null) {
              this.queryAutocomplete(/* clearMatches= */ true);
            }
            this.focusInput();
            return attachment;
          } catch (e) {
            if (pendingRequest &&
                !this.pendingDelayedTabRequests_.has(pendingRequest)) {
              return null;
            }
            const err = e as ContextUploadErrorType;
            const errorKey = FILE_VALIDATION_ERRORS_MAP.get(err);
            if (errorKey) {
              this.errorMessage = this.i18n(errorKey);
            }
            return null;
          } finally {
            if (pendingRequest) {
              this.pendingDelayedTabRequests_.delete(pendingRequest);
              this.requestUpdate();
            }
          }
        }

        async keepMenuOpenForMultiSelection() {
          // When context management is enabled, selecting a tab closes the menu
          // unless `keepMenuOpenOnTabSelect` is enabled.
          // When context management is disabled, always keep the menu open.
          if (this.contextManagementInComposeboxEnabled &&
              !this.keepMenuOpenOnTabSelect) {
            return;
          }
          this.shareTabsFlyoutOpen = true;
          await this.updateComplete;
          const entrypointAndMenu = this.getContextEntrypointElement();
          if (entrypointAndMenu) {
            (entrypointAndMenu as ContextualEntrypointAndMenuElement)
                .openMenuForMultiSelection();
          }
        }

        async handleFuseboxAction(request: ComposeboxFuseboxActionRequest) {
          const action = request.fuseboxAction;
          let text = request.suggestion;
          if (action) {
            switch (action.queryActionOverride) {
              case QueryActionOverride.kHint:
                // An empty suggestion keeps the default placeholder instead of
                // blanking it.
                this.fuseboxChipHint_ = request.suggestion || null;
                this.updateInputPlaceholder();
                text = '';
                break;
              case QueryActionOverride.kPaste:
                this.focusInput();
                break;
              case QueryActionOverride.kDefault:
                break;
              default:
                assertNotReachedCase(action.queryActionOverride);
            }
          }
          const fuseboxActionState: ComposeboxState = {
            text,
            files: request.files,
            mode: action?.preselectedTool ?? ToolMode.kUnspecified,
            model: action?.preselectedModel ?? ModelMode.kUnspecified,
            suggestInventory: action?.preferredInventory ?? undefined,
            // <if expr="not is_android">
            smartTabSharingActive: false,
            // </if>
          };
          this.preserveModelForState_ =
              this.dynamicAimFulfillmentEnabled ? fuseboxActionState : null;
          this.state = fuseboxActionState;

          if (action?.preselectedInputSource) {
            switch (action.preselectedInputSource) {
              case InputSource.kInputSourceGallery:
                this.getFileInputsElement()?.openImagePicker();
                break;
              case InputSource.kInputSourceFilePicker:
                this.getFileInputsElement()?.openFilePicker();
                break;
              case InputSource.kInputSourceTabPicker:
                await this.openTabPicker_();
                break;
              case InputSource.kInputSourceVoice:
                this.onVoiceSearchButtonClick();
                break;
              default:
                break;
            }
          }
        }

        private async openTabPicker_() {
          const contextEntrypoint = this.getContextEntrypointElement();
          if (!(contextEntrypoint instanceof
                ContextualEntrypointAndMenuElement)) {
            return;
          }
          if (!this.inputState) {
            const connectionGeneration = this.connectionGeneration_;
            const inputStateVersion = this.inputStateVersion_;
            const pullId = ++this.nextInputStatePullId_;
            const response = await this.getSearchboxHandler().getInputState();
            if (!this.isConnected ||
                connectionGeneration !== this.connectionGeneration_) {
              return;
            }
            if (response) {
              this.applyPulledInputState_(
                  response.state, inputStateVersion, pullId);
            }
          }
          this.shareTabsFlyoutOpen = true;
          await this.refreshTabSuggestions(true);
          await this.updateComplete;
          (await contextEntrypoint.getEntrypoint())?.click();
        }

        async updateState(state: Partial<ComposeboxState>) {
          await this.applyState_(state, /*preserveModel=*/ false);
        }

        private async applyState_(
            state: Partial<ComposeboxState>, preserveModel: boolean) {
          if (!this.inputState) {
            // Block submission across the `getInputState()` await when the
            // state carries delayed tabs; their own guards start only below.
            const pendingRequest = this.shouldWaitForDelayedTabContext() &&
                    (state.files ||
                     []).some(file => 'tabId' in file && file.delayUpload) ?
                {} :
                null;
            if (pendingRequest) {
              this.pendingDelayedTabRequests_.add(pendingRequest);
              this.requestUpdate();
            }
            try {
              const connectionGeneration = this.connectionGeneration_;
              const inputStateVersion = this.inputStateVersion_;
              const pullId = ++this.nextInputStatePullId_;
              const inputStateResponse =
                  await this.getSearchboxHandler().getInputState();
              // Check if disconnected or a newer applyState_ is running and we
              // can quit.
              if (!this.isConnected ||
                  connectionGeneration !== this.connectionGeneration_ ||
                  state !== this.state ||
                  (pendingRequest &&
                   !this.pendingDelayedTabRequests_.has(pendingRequest))) {
                return;
              }
              if (inputStateResponse) {
                this.applyPulledInputState_(
                    inputStateResponse.state, inputStateVersion, pullId);
              }
            } finally {
              if (pendingRequest) {
                this.pendingDelayedTabRequests_.delete(pendingRequest);
                this.requestUpdate();
              }
            }
          }

          this.suggestInventory = state.suggestInventory ?? null;

          const text = state.text || '';
          const files = state.files || [];
          const mode = state.mode ?? ToolMode.kUnspecified;
          let model = state.model ?? ModelMode.kUnspecified;

          this.activeQueryId = -1;
          if (text) {
            this.input = text;
            this.lastQueriedInput = text;
          }
          const isToolChanging = mode !== ToolMode.kUnspecified &&
              mode !== this.inputState?.activeTool;
          if (files.length > 0 || state.error !== undefined) {
            const dataTransfer = new DataTransfer();
            const driveUploads: DriveUpload[] = [];
            for (const file of files) {
              if ('tabId' in file) {
                if (file.origin === TabAttachmentSource.kContextMenu) {
                  this.keepMenuOpenForMultiSelection();
                }
                this.addTabContextHandleCallback({
                  tabId: file.tabId,
                  title: file.title,
                  url: file.url,
                  delayUpload: file.delayUpload,
                  origin: file.origin,
                });
              } else if ('mimeType' in file) {
                driveUploads.push(file);
              } else if (isBrowserFileUpload(file)) {
                this.addFileContextFromBrowser(file.token, file.fileInfo);
              } else {
                dataTransfer.items.add(file.file);
              }
            }
            this.processFiles(dataTransfer.files);
            if (driveUploads.length > 0 || state.error !== undefined) {
              this.addDriveUploads(driveUploads, state.error);
            }
          }
          if (mode !== ToolMode.kUnspecified) {
            this.handleToolClick(mode, /*allowToggleOff=*/ false);
          }

          if (model === ModelMode.kUnspecified && state.enterAimMode) {
            this.enterAimMode_();
          } else if (model !== ModelMode.kUnspecified || !preserveModel) {
            if (model === ModelMode.kUnspecified) {
              model = this.getDefaultModel_();
            }
            // With dynamic AIM fulfillment, a model enters AI Mode and no model
            // leaves it, including AI Mode left over from an outside click on
            // a composebox with content.
            this.getSearchboxHandler().setActiveModelMode(
                model, /*isSetByAim=*/ false);
          }
          // Query autocomplete after applying tool/model state so that on the
          // FIFO `searchboxHandler` pipe, `QueryAutocomplete` sees the updated
          // `InputState` (`will_fulfill_in_aim` and `active_model`).
          if (this.showZps && files.length === 0 && !isToolChanging) {
            this.queryAutocomplete(/* clearMatches= */ false);
          }
          this.updateInputPlaceholder();
        }

        async onContextMenuClosed() {
          this.contextMenuOpened = false;
          // Force reset of the flyout open state so that the flyout is closed
          // when the main context menu is reopened.
          this.shareTabsFlyoutOpen = false;

          await this.updateComplete;
          this.focusInput();
        }

        private getSortedTabSuggestions_(suggestions: TabInfo[]): TabInfo[] {
          const selectedTabIds = new Set(this.addedTabsIds.keys());
          const restoredTabIds = this.contextManagementInComposeboxEnabled ?
              new Set(
                  (this.aimThreadRestoredTabs || []).map(tab => tab.tabId)) :
              new Set<number>();

          const selected =
              suggestions.filter(tab => selectedTabIds.has(tab.tabId));
          const restored = suggestions.filter(tab => {
            return restoredTabIds.has(tab.tabId) &&
                !selectedTabIds.has(tab.tabId);
          });
          const other = suggestions.filter(tab => {
            return !selectedTabIds.has(tab.tabId) &&
                !restoredTabIds.has(tab.tabId);
          });

          return [...selected, ...restored, ...other];
        }

        onContextMenuOpened() {
          this.browserTabContextAdded = false;
          this.contextMenuOpened = true;
          if (this.tabSuggestionsState === TabSuggestionsState.LOADED) {
            this.tabSuggestions =
                this.getSortedTabSuggestions_(this.tabSuggestions);
            if (this.inputState) {
              const {allowedInputTypes, disabledInputTypes} = this.inputState;
              if (allowedInputTypes.includes(InputType.kBrowserTab) &&
                  !disabledInputTypes.includes(InputType.kBrowserTab) &&
                  this.tabSuggestions.length > 0) {
                recordInputTypeShown(
                    InputType.kBrowserTab, this.composeboxSource, 'AimPopup');
              }
            }
          } else {
            this.refreshTabSuggestions();
          }
          this.getPageHandler().onContextMenuOpened();

          if (this.inputState) {
            const {allowedInputTypes, disabledInputTypes} = this.inputState;
            for (const inputType of allowedInputTypes) {
              if (inputType !== InputType.kBrowserTab &&
                  !disabledInputTypes.includes(inputType)) {
                recordInputTypeShown(
                    inputType, this.composeboxSource, 'AimPopup');
              }
            }

            const {allowedTools, disabledTools} = this.inputState;
            for (const tool of allowedTools) {
              if (!disabledTools.includes(tool)) {
                recordToolModeShown(tool, this.composeboxSource, 'AimPopup');
              }
            }

            const {allowedModels, disabledModels} = this.inputState;
            for (const model of allowedModels) {
              if (!disabledModels.includes(model)) {
                recordModelModeShown(model, this.composeboxSource, 'AimPopup');
              }
            }
          }
        }

        onVoiceSearchButtonClick() {
          if (this.inVoiceSearchMode) {
            return;
          }
          this.inVoiceSearchMode = true;
          this.hasVoiceSearchError = false;
          this.animationState = GlowAnimationState.LISTENING;
          this.onVoiceSearchStarted();
          this.shadowRoot
              .querySelector<ComposeboxVoiceSearchElement>(
                  'cr-composebox-voice-search')
              ?.start();
        }

        // Overridable hook called when voice search starts.
        onVoiceSearchStarted() {}

        onFileChange(e: CustomEvent<{files: FileList}>) {
          this.processFiles(e.detail.files);
          recordContextAdditionMethod(
              ComposeboxContextAddedMethod.CONTEXT_MENU, this.composeboxSource);
        }

        onPaste(event: ClipboardEvent) {
          if (!this.dragAndDropEnabled || !event.clipboardData?.items) {
            return;
          }

          const dataTransfer = new DataTransfer();

          for (const item of event.clipboardData.items) {
            if (item.kind === 'file') {
              const file = item.getAsFile();
              if (file) {
                dataTransfer.items.add(file);
              }
            }
          }

          const fileList: FileList = dataTransfer.files;

          if (fileList.length > 0) {
            event.preventDefault();
            this.processFiles(fileList);
            recordContextAdditionMethod(
                ComposeboxContextAddedMethod.COPY_PASTE, this.composeboxSource);
          }
        }

        onDeleteFile(
            e: CustomEvent<
                {uuid: UnguessableToken, fromUserAction?: boolean}>) {
          this.deleteFile(e.detail.uuid, e.detail.fromUserAction);
        }

        onCancelClick() {
          if (this.hasContent()) {
            const hadActiveTool = !!this.inputState &&
                this.inputState.activeTool !== ToolMode.kUnspecified;
            this.clearAllInputs(
                /* querySubmitted= */ false,
                /* shouldBlockAutoSuggestedTabs= */ true);
            this.focusInput();
            if (!hadActiveTool) {
              this.queryAutocomplete(/* clearMatches= */ true);
            }

            if (!this.disableCaretColorAnimation && this.willFulfillInAim) {
              this.getInputElement().resetCaret();
            }
          } else {
            this.closeComposebox();
          }
        }

        onSubmitFocusin() {
          // Matches should always be greater than 0 due to verbatim match.
          if (this.input && !this.selectedMatch) {
            this.selectFirstMatch();
          }
        }

        onSubmitClick(e: MouseEvent|KeyboardEvent) {
          if (this.hasPendingDelayedTabContext_()) {
            return;
          }
          if (this.hasFiles() ||
              this.inputState?.activeTool !== ToolMode.kUnspecified) {
            this.getPageHandler().notifyComposeboxQuerySubmittedWithContext();
          }
          this.submitQuery(e);
        }

        // SEND is held while a submission navigates away, so clearing the
        // input on submit doesn't flash the button back to EXIT/ENTER.
        getAimButtonMode(): AimButtonMode {
          if (this.submitEnabled || this.submitting) {
            return AimButtonMode.SEND;
          }
          return this.willFulfillInAim ? AimButtonMode.EXIT :
                                         AimButtonMode.ENTER;
        }

        // Only SEND depends on whether the query can be submitted, so
        // ENTER/EXIT is never disabled by an empty or invalid query.
        isAimButtonDisabled(): boolean {
          return this.submitEnabled && !this.canSubmitFilesAndInput;
        }

        onAimButtonFocusin() {
          if (this.submitEnabled) {
            this.onSubmitFocusin();
          }
        }

        // Requests AI Mode via the default (or fallback) model;
        // `InputStateModel` replies via `onInputStateChanged()` to update
        // `willFulfillInAim`.
        private enterAimMode_() {
          this.getSearchboxHandler().setActiveModelMode(
              this.getDefaultModel_(/*enterAimMode=*/ true),
              /*isSetByAim=*/ false);
        }

        // Focuses the input once `<cr-composebox-input>` has rendered the new
        // placeholder, so that screen readers announce the AI Mode placeholder
        // on focus rather than the stale SRP one.
        private async focusInputAfterRender_() {
          await this.getInputElement().updateComplete;
          if (!this.isConnected || !this.willFulfillInAim || this.submitting) {
            return;
          }
          this.focusInput();
        }

        onAimButtonClick(e: CustomEvent<KeyboardEvent|MouseEvent>) {
          const mode = this.getAimButtonMode();
          switch (mode) {
            case AimButtonMode.ENTER:
              this.pendingAimEntryFocus_ = true;
              this.enterAimMode_();
              if (this.showZps) {
                this.queryAutocomplete(/* clearMatches= */ true);
              }
              return;
            case AimButtonMode.EXIT:
              // Closes the composebox directly. `onCancelClick()` is not reused
              // because with an active tool it clears the inputs instead of
              // closing.
              this.closeComposebox();
              return;
            case AimButtonMode.SEND:
              if (this.submitEnabled) {
                if (!this.willFulfillInAim && this.canSubmitQuery_()) {
                  // `setActiveModelMode()` precedes `openAutocompleteMatch()` /
                  // `submitQuery()` on the FIFO `searchboxHandler` pipe without
                  // unselecting dropdown matches.
                  this.enterAimMode_();
                }
                this.onSubmitClick(e.detail);
              }
              return;
            default:
              assertNotReachedCase(mode);
          }
        }

        // =====================================================================
        // Common helper methods
        // =====================================================================

        closeMenu() {
          const entrypointAndMenu = this.getContextEntrypointElement();
          if (entrypointAndMenu instanceof ContextualEntrypointAndMenuElement) {
            entrypointAndMenu.closeMenu();
          }
        }

        deleteFileContext(
            uuidToDelete: UnguessableToken, _fromUserAction?: boolean) {
          this.attachedContext =
              new Map([...this.attachedContext.entries()].filter(
                  ([uuid, _]) => uuid !== uuidToDelete));
          this.getSearchboxHandler().deleteContext(
              uuidToDelete, /*fromAutoSuggestedChip=*/ false);
        }

        deleteFile(uuidToDelete: UnguessableToken, fromUserAction?: boolean):
            ComposeboxFile|null {
          const file =
              uuidToDelete ? this.attachedContext.get(uuidToDelete) : null;

          if (!file) {
            return null;
          }

          if (file?.tabId) {
            this.addedTabsIds = new Map([...this.addedTabsIds.entries()].filter(
                ([id, _]) => id !== file.tabId));
          }

          if (fromUserAction === true) {
            const isTab = !!file?.tabId;
            const deletionType = isTab ?
                ContextualSearchInputStateDeletionType.TAB :
                ContextualSearchInputStateDeletionType.FILE;
            const metricName =
                `ContextualSearch.UserAction.InputStateDeletion.${
                    this.composeboxSource}`;
            recordEnumerationValue(
                metricName, deletionType,
                ContextualSearchInputStateDeletionType.MAX_VALUE + 1);

            const typeStr = isTab ? 'Tab' : 'File';
            const userActionName =
                `ContextualSearch.UserAction.InputStateDeletion.${typeStr}.${
                    this.composeboxSource}`;
            recordUserAction(userActionName);
          }

          this.deleteFileContext(uuidToDelete, fromUserAction);
          this.focusInput();
          return file;
        }

        focusInput() {
          this.getInputElement().inputElement.focus();
        }

        hasContent(ignoreAutoAddedTabs: boolean = false): boolean {
          return this.inputModel.hasContent(ignoreAutoAddedTabs);
        }

        clearInput() {
          this.input = '';
          this.activeQueryId = -1;
          this.lastQueriedInput = '';
          this.getDropdownElement().unselect();
        }

        clearAllInputs(
            querySubmitted: boolean, shouldBlockAutoSuggestedTabs: boolean) {
          this.resetDelayedTabContextRequests_();
          this.clearInput();
          this.getInputElement().resetHeight();
          // Let `querySubmit` handle clearing files if the tool mode is a tool
          // mode that should be cleared after submitting. For all other general
          // clearing, clear input here.
          if (!querySubmitted || this.clearAllInputsWhenSubmittingQuery) {
            this.resetModes();
            if (this.shouldResetRestoredTabs(querySubmitted)) {
              this.resetRestoredTabs();
            }
          }

          // `undeletableFiles` is for files; `SubmitCleanup()` still deletes
          // TABS only after this, regardless of `undeletableFiles`. Adding tabs
          // to `undeletableFiles` does nothing to prevent deletion from
          // `this.attachedContext`. Adding files to `undeletableFiles` does
          // prevent deletion.
          const undeletableFiles = Array.from(this.attachedContext.values())
                                       .filter(file => !file.isDeletable);
          if (undeletableFiles.length !== this.attachedContext.size) {
            this.attachedContext =
                new Map(undeletableFiles.map(file => [file.uuid, file]));
            const addedTabsIds = new Map<number, UnguessableToken>();
            for (const file of undeletableFiles) {
              if (file.tabId) {
                addedTabsIds.set(file.tabId, file.uuid);
              }
            }
            this.addedTabsIds = addedTabsIds;
          }
          // `pendingUploads` and `fileUploadsComplete` are derived from
          // `attachedContext`, so the files that were just dropped above stop
          // counting as pending without any bookkeeping here.
          this.smartComposeInlineHint = '';
          this.resetSmartComposeStats();
          // Ask the searchbox handler to clear its own state when the clear all
          // button is clicked. Otherwise, it will clear its own state when mojo
          // submit query is sent.
          // TODO(crbug.com/532712756): Browser process should fully own
          // clearing logic, and frontend should listen and follow which files
          // browser process says to keep. This is better than having to
          // maintain and align two different hard coded logic for clearing
          // files across composebox (here) and browser process code (session
          // handle). `restoredTabs` is the server telling the frontend which
          // tabs are persistent, but the logic for clearing context on
          // submit/clear all should still be handled by browser process, not
          // frontend and browser process.
          if (!querySubmitted) {
            this.getSearchboxHandler().clearFiles(shouldBlockAutoSuggestedTabs);
          }
          if (this.inVoiceSearchMode) {
            this.voiceSearchEndCleanup();
          }
        }

        handleProcessFilesError(error: ProcessFilesError) {
          if (error === ProcessFilesError.NONE) {
            return;
          }

          let metric = ComposeboxFileValidationError.NONE;

          switch (error) {
            case ProcessFilesError.MAX_FILES_EXCEEDED:
              metric = ComposeboxFileValidationError.TOO_MANY_FILES;
              this.errorMessage = this.i18n('maxFilesReachedError');
              break;
            case ProcessFilesError.MAX_IMAGES_EXCEEDED:
              metric = ComposeboxFileValidationError.TOO_MANY_FILES;
              this.errorMessage = this.i18n('maxImagesReachedError');
              break;
            case ProcessFilesError.MAX_PDFS_EXCEEDED:
              metric = ComposeboxFileValidationError.TOO_MANY_FILES;
              this.errorMessage = this.i18n('maxPdfsReachedError');
              break;
            case ProcessFilesError.FILE_EMPTY:
              metric = ComposeboxFileValidationError.FILE_EMPTY;
              this.errorMessage =
                  this.i18n('composeboxFileUploadInvalidEmptySize');
              break;
            case ProcessFilesError.FILE_TOO_LARGE:
            case ProcessFilesError.IMAGE_TOO_LARGE:
              metric = ComposeboxFileValidationError.FILE_SIZE_TOO_LARGE;
              this.errorMessage = this.i18n(
                  'composeboxFileUploadInvalidTooLarge',
                  this.getMaxFileSizeMiB_(
                      error === ProcessFilesError.IMAGE_TOO_LARGE));
              break;
            case ProcessFilesError.INVALID_TYPE:
              this.errorMessage = this.i18n('composeFileTypesAllowedError');
              break;
            case ProcessFilesError.FILE_UPLOAD_NOT_ALLOWED:
              this.errorMessage = this.i18n('composeboxFileUploadNotAllowed');
              break;
            default:
              break;
          }

          this.recordFileValidationMetric(metric);
          this.closeMenu();
        }

        isFileAllowed(fileType: string): boolean {
          if (this.lensSendRawFileMediaTypesEnabled) {
            return true;
          }
          return this.isMimeTypeAllowed(fileType, this.imageFileTypes) ||
              this.isMimeTypeAllowed(fileType, this.attachmentFileTypes);
        }

        isMimeTypeAllowed(mimeType: string, allowedTypes: string[]): boolean {
          const lowerMimeType = mimeType.toLowerCase();
          return allowedTypes.some(type => {
            if (type.endsWith('/*')) {
              const prefix = type.slice(0, -1);
              return lowerMimeType.startsWith(prefix);
            }
            return lowerMimeType === type;
          });
        }

        getInputType(type: string): InputType {
          if (type === 'tab') {
            return InputType.kBrowserTab;
          }
          if (type === 'image') {
            return InputType.kLensImage;
          }
          if (type === 'pdf') {
            return InputType.kLensFile;
          }

          if (this.imageFileTypes.some(t => {
                if (t.endsWith('/*')) {
                  const prefix = t.slice(0, -1);
                  return type.startsWith(prefix);
                }
                return type === t;
              })) {
            return InputType.kLensImage;
          }

          // Arbitrary file types are treated as Lens files.
          return InputType.kLensFile;
        }

        resetModes() {
          const previousTool = this.inputState?.activeTool;
          if (previousTool !== ToolMode.kUnspecified) {
            this.showContextMenuDescription =
                this.contextMenuDescriptionEnabled;
            this.handleToolModeUpdate(ToolMode.kUnspecified);
          }
        }

        // If context management flag is on, do not delete persisted
        // (restored) tabs unless the source is Omnibox or
        // clearAllInputsWhenSubmittingQuery is set on query submission.
        shouldResetRestoredTabs(querySubmitted: boolean = false): boolean {
          return this.composeboxSource === 'Omnibox' ||
              (querySubmitted && this.clearAllInputsWhenSubmittingQuery) ||
              !this.contextManagementInComposeboxEnabled;
        }

        resetRestoredTabs() {
          this.aimThreadRestoredTabs = [];
          this.hasCachedSubmittedTabsThisTurn = false;
        }

        // Returns the default model if one should be selected: always without
        // dynamic AIM fulfillment, otherwise only to enter AI Mode (e.g. from
        // the AI Mode button).
        private getDefaultModel_(enterAimMode: boolean = false): number {
          if (!this.dynamicAimFulfillmentEnabled || enterAimMode) {
            const defaultModel = this.inputState?.allowedModels[0];
            if (defaultModel !== undefined) {
              return defaultModel;
            }
            if (this.dynamicAimFulfillmentEnabled && enterAimMode) {
              // Fall back to `kGeminiRegular` when `allowedModels` is empty so
              // `InputStateModel::SetActiveModel()` still latches
              // `aim_mode_active_` (`ComputeFulfillment()` clamps
              // `active_model` back to `kUnspecified` and emits `udm=50` when
              // `allowed_models` is empty).
              return ModelMode.kGeminiRegular;
            }
          }
          return ModelMode.kUnspecified;
        }

        // Re-applies the active model, or selects the default if one should be
        // auto-selected (not with dynamic AIM fulfillment).
        setDefaultModel() {
          const model =
              (this.inputState?.activeModel &&
               this.inputState.activeModel !== ModelMode.kUnspecified) ?
              this.inputState.activeModel :
              this.getDefaultModel_();
          if (model !== ModelMode.kUnspecified) {
            this.getSearchboxHandler().setActiveModelMode(
                model, /*isSetByAim=*/ false);
          }
        }

        resetToolsAndModels() {
          if (this.inputState) {
            this.getSearchboxHandler().setActiveToolMode(
                ToolMode.kUnspecified, /*isSetByAim=*/ false);
            this.getSearchboxHandler().setActiveModelMode(
                ModelMode.kUnspecified, /*isSetByServer=*/ false);
          }
        }

        closeDropdown() {
          this.clearAutocompleteMatches();
        }

        /**
         * @param afterSubmit Whether the composebox is closing right after a
         *     query was submitted from it, as opposed to the user dismissing
         *     it. Forwarded in the `close-composebox` event so hosts that
         *     close on submit themselves can skip the request.
         */
        closeComposebox(afterSubmit: boolean = false) {
          this.pendingAimEntryFocus_ = false;
          this.resetDelayedTabContextRequests_();
          if (!afterSubmit) {
            this.resetModes();
            this.getSearchboxHandler().clearFiles(
                /*shouldBlockAutoSuggestedTabs=*/ false);
            // With dynamic AIM fulfillment, clearing the model (after the
            // files) leaves AI Mode.
            this.resetToolsAndModels();
          }
          this.suggestInventory = null;
          // <if expr="not is_android">
          if (this.smartTabSharingVisible && !afterSubmit && !this.submitting) {
            this.smartTabSharingActive = false;
            const generation = ++this.smartTabSharingUpdateGeneration_;
            ComposeboxProxyImpl.getInstance().resetSmartTabSharing().then(
                ({active}) => {
                  if (generation === this.smartTabSharingUpdateGeneration_) {
                    this.smartTabSharingActive = active;
                  }
                });
          }
          // </if>
          this.fire(
              'close-composebox', {composeboxText: this.input, afterSubmit});
        }

        handleEscapeKeyLogic() {
          if (!this.closeOnEscape && this.hasContent()) {
            const hadActiveTool = !!this.inputState &&
                this.inputState.activeTool !== ToolMode.kUnspecified;
            this.clearAllInputs(
                /* querySubmitted= */ false,
                /* shouldBlockAutoSuggestedTabs= */ false);
            this.focusInput();
            if (!hadActiveTool) {
              this.queryAutocomplete(/* clearMatches= */ true);
            }
          } else {
            this.closeComposebox();
          }
        }

        private canSubmitQuery_(): boolean {
          return !this.hasPendingDelayedTabContext_() &&
              this.canSubmitFilesAndInput && this.hasValidQuery();
        }

        submitQuery(e?: KeyboardEvent|MouseEvent) {
          if (!this.canSubmitQuery_()) {
            return;
          }
          // Submissions do not need a mouse or keyboard event to be submitted.
          // For example, inputs that are injected into the composebox can be
          // set to submit immediately after injection.
          const mouseButton = (e as MouseEvent)?.button ?? 0;
          const altKey = e?.altKey ?? false;
          const ctrlKey = e?.ctrlKey ?? false;
          const metaKey = e?.metaKey ?? false;
          const shiftKey = e?.shiftKey ?? false;

          // If there is a match that is selected, open that match, else follow
          // the non-autocomplete submission flow. The non-autocomplete
          // submission flow will not have omnibox metrics recorded for it.
          if (this.selectedMatchIndex >= 0) {
            assert(this.result);
            const match = this.result.matches[this.selectedMatchIndex];
            assert(match);
            this.getSearchboxHandler().setSmartComposeStats(
                this.smartComposeStats);

            const viaKeyboard = !!e && e instanceof KeyboardEvent;
            this.getSearchboxHandler().openAutocompleteMatch(
                this.result.sequenceId, this.selectedMatchIndex,
                match.destinationUrl,
                /*areMatchesShowing=*/ true,
                /*mouseButton=*/ mouseButton, {
                  altKey: altKey,
                  ctrlKey: ctrlKey,
                  metaKey: metaKey,
                  shiftKey: shiftKey,
                },
                /*viaKeyboard=*/ viaKeyboard);
          } else {
            this.getSearchboxHandler().submitQuery(
                this.input.trim(), mouseButton, altKey, ctrlKey, metaKey,
                shiftKey, /*isVoiceSearch=*/ false);
          }

          this.submitCleanup();
          // Only close the composebox when opening in a new tab because
          // doing so in the current tab causes a visual jitter where the
          // composebox closes before the new results page finishes loading.
          if (ctrlKey || metaKey || shiftKey) {
            this.closeComposebox(/* afterSubmit= */ true);
          }
        }

        private syncInputToSelectedMatch_() {
          if (this.selectedMatch &&
              this.shouldPreviewMatchInInput_(
                  this.selectedMatch, this.selectedMatchIndex)) {
            // Update the input.
            if (this.input !== this.selectedMatch.fillIntoEdit) {
              this.shouldResetInputHeightOnUpdate_ = true;
              this.input = this.selectedMatch.fillIntoEdit;
            }
          } else if (!this.selectedMatch && !this.lastQueriedInput) {
            // This is for cases when focus leaves the matches/input in
            // zero-state.
            // If there was already text in the input do not clear it.
            // Only clear input when not empty, otherwise this impacts
            // suggestions getting fetched for zero state.
            if (this.input) {
              this.input = '';
              this.activeQueryId = -1;
              this.lastQueriedInput = '';
              this.shouldUnselectDropdownOnUpdate_ = true;
            }
          } else if (this.input !== this.lastQueriedInput) {
            // Reset the input back to the last queried value (which is ''
            // in zero-state) when focus leaves the match or a match that is
            // not previewed is selected.
            this.shouldResetInputHeightOnUpdate_ = true;
            this.input = this.lastQueriedInput;
          }
        }

        // The default match at index 0 represents the user's current input
        // rather than a suggestion preview (its `fillIntoEdit` collapses
        // whitespace, which would strip trailing spaces). `kHint` matches only
        // set the placeholder when accepted, and rich image matches are not
        // text queries, so none of these replace the user's input.
        private shouldPreviewMatchInInput_(
            match: AutocompleteMatch, matchIndex: number): boolean {
          if (matchIndex === 0 && match.allowedToBeDefaultMatch) {
            return false;
          }
          if (this.richImageSuggestionsEnabled &&
              match.suggestTemplate.style === SuggestStyle.kRichImage) {
            return false;
          }
          return !this.shouldHandleSuggestionFuseboxActions() ||
              match.suggestTemplate.fuseboxAction?.queryActionOverride !==
              QueryActionOverride.kHint;
        }

        private maybeHandleSuggestionFuseboxAction_(
            match: AutocompleteMatch, event?: Event): boolean {
          const action = match.suggestTemplate.fuseboxAction;
          if (!this.shouldHandleSuggestionFuseboxActions() || !action ||
              action.queryActionOverride === QueryActionOverride.kDefault) {
            return false;
          }

          if (this.richImageSuggestionsEnabled &&
              match.suggestTemplate.style === SuggestStyle.kRichImage) {
            recordRichImageSuggestClicked(this.composeboxSource);
          }

          const request: ComposeboxFuseboxActionRequest = {
            suggestion: match.fillIntoEdit,
            files: [],
            fuseboxAction: action,
          };
          event?.preventDefault();
          this.clearAutocompleteMatches();
          void this.handleFuseboxAction(request);
          return true;
        }

        cacheSubmittedTabs() {
          if (!this.contextManagementInComposeboxEnabled ||
              this.clearAllInputsWhenSubmittingQuery) {
            return;
          }
          if (this.hasCachedSubmittedTabsThisTurn) {
            return;
          }
          if (this.addedTabsIds && this.addedTabsIds.size > 0) {
            const submittedTabs = this.getSharedTabs();
            if (submittedTabs.length > 0) {
              this.aimThreadRestoredTabs = [
                ...this.aimThreadRestoredTabs,
                ...submittedTabs,
              ];
              this.hasCachedSubmittedTabsThisTurn = true;
            }
          }
        }

        submitCleanup() {
          const singleTabFile = Array.from(this.attachedContext.values())
                                    .find(file => !!file.singleTabType);
          if (singleTabFile) {
            recordSingleTabMenuItemAction(
                singleTabFile.singleTabType === SingleTabType.CURRENT_TAB ?
                    SingleTabMenuItemAction.CURRENT_TAB_SUBMITTED :
                    SingleTabMenuItemAction.RECENT_TAB_SUBMITTED,
                this.composeboxSource);
          }
          this.submitting = true;
          this.clearAutocompleteMatches();
          this.resetSmartComposeStats();
          this.animationState = GlowAnimationState.SUBMITTING;
          this.cacheSubmittedTabs();
          if (this.addedTabsIds && this.addedTabsIds.size > 0) {
            const activeTabsArray = Array.from(this.addedTabsIds.keys());

            for (const tabId of activeTabsArray) {
              const token = this.addedTabsIds.get(tabId);
              if (token) {
                this.attachedContext.delete(token);
                this.addedTabsIds.delete(tabId);
              }
            }

            this.attachedContext = new Map(this.attachedContext);
            this.addedTabsIds = new Map(this.addedTabsIds);
          }
          if (this.clearAllInputsWhenSubmittingQuery) {
            this.clearAllInputs(
                /* querySubmitted= */ true,
                /* shouldBlockAutoSuggestedTabs= */ false);
            this.resetRestoredTabs();
          }
          this.fire('composebox-submit');
          this.hasCachedSubmittedTabsThisTurn = false;
        }

        hasImageFiles(): boolean {
          return Array.from(this.attachedContext.values())
              .some(file => file.type.includes('image'));
        }

        hasMatches(): boolean {
          return !!(this.result && this.result.matches.length > 0);
        }

        selectFirstMatch() {
          if (this.result?.matches.length) {
            this.getDropdownElement().selectFirst();
          }
        }

        hasFiles(): boolean {
          return this.inputModel.hasFiles();
        }

        hasMultipleFiles(): boolean {
          return this.inputModel.hasMultipleFiles();
        }

        resetSmartComposeStats() {
          this.smartComposeStats = {
            enabled: loadTimeData.getBoolean('composeboxSmartComposeEnabled'),
            shownCount: 0,
            acceptedCount: 0,
            charactersAccepted: 0,
            shownLength: 0,
          };
        }

        queryAutocomplete(
            clearMatches: boolean,
            inputMethod: InputMethod = InputMethod.kKeyboard) {
          if (clearMatches) {
            this.clearAutocompleteMatches();
          }
          this.activeQueryId = this.nextQueryId_++;
          this.lastQueriedInput = this.input;
          this.haveReceivedSynchronousAutocompleteResponse = false;
          // Get the cursor position from the DOM. Since DOM updates are async
          // in lit, if the input was set via code rather than user interaction,
          // the cursor position fetched from the dom would be stale, so use the
          // text length instead, since that's what the dom cursor position will
          // be set to once the update propagates.
          const cursorPosition = this.input !== this.getInputElement().input ?
              this.input.length :
              this.getInputElement().getSelectionEnd();
          this.getSearchboxHandler().queryAutocomplete(
              this.activeQueryId, /*tabId=*/ null, this.input,
              /*preventInlineAutocomplete=*/ false, cursorPosition,
              this.suggestInventory ?? SuggestInventory.kDefault,
              /*isOnFocus=*/ !this.input, /*keyword=*/ '', inputMethod);
        }

        clearAutocompleteMatches() {
          this.showDropdown = false;
          this.result = null;
          this.getDropdownElement().unselect();
          // Mirror the unselect now rather than waiting for the dropdown's
          // change event, so that any match preview is dropped in the same
          // update as state set by the caller.
          const hadSelectedMatch = this.selectedMatchIndex !== -1;
          this.selectedMatchIndex = -1;
          this.selectedMatch = null;
          if (hadSelectedMatch) {
            this.syncInputToSelectedMatch_();
          }
          this.getSearchboxHandler().stopAutocomplete(/*clearResult=*/ true);
          // Autocomplete sends updates once it is stopped. Invalidate those
          // results by setting `activeQueryId` to -1.
          this.activeQueryId = -1;
        }

        /**
         * Resets composebox state for a new session or popup lifecycle
         * handover.
         */
        resetSession() {
          this.pendingAimEntryFocus_ = false;
          this.preserveModelForState_ = null;
          // <if expr="not is_android">
          const wasSubmitting = this.submitting;
          // </if>
          this.submitting = false;
          this.clearAllInputs(
              /* querySubmitted= */ false,
              /* shouldBlockAutoSuggestedTabs= */ false);
          this.clearAutocompleteMatches();
          this.resetToolsAndModels();
          this.clearVoicePermissionPromptState_();
          // <if expr="not is_android">
          // Smart tab sharing choices are per session, but the browser-side
          // state outlives the page's session (e.g. a warm popup), so ask the
          // browser to forget it and adopt the resulting default. Avoid
          // resetting if the session was reset as part of a query submission
          // (e.g. opening in a new tab via Ctrl+Enter), because the browser
          // is still contextualizing the query with the submitted STS state.
          if (this.smartTabSharingVisible && !wasSubmitting) {
            const generation = ++this.smartTabSharingUpdateGeneration_;
            ComposeboxProxyImpl.getInstance().resetSmartTabSharing().then(
                ({active}) => {
                  if (generation === this.smartTabSharingUpdateGeneration_) {
                    this.smartTabSharingActive = active;
                  }
                });
          }
          // </if>
        }

        computeSubmitEnabled(): boolean {
          // `submitEnabled` controls the visibility of the submit button.
          // Since files can be added but technically not be submittable (like
          // injected inputs), this needs to check if any files are present to
          // show the submit button. The button will still appear disabled
          // because that is controlled by `canSubmitFilesAndInput`.
          return this.inputModel.canSubmit();
        }

        /**
         * Returns whether every attached file has finished uploading, based on
         * the current status of each entry in `attachedContext`. A file counts
         * as still uploading until its status reaches a terminal one.
         */
        computeFileUploadsComplete(): boolean {
          // An in-flight delayed `addTabContext()` has no file yet to carry
          // a non-terminal status, so it is counted here explicitly.
          if (this.pendingDelayedTabRequests_.size > 0) {
            return false;
          }
          for (const file of this.attachedContext.values()) {
            if (!isContextUploadStatusTerminal(file.status)) {
              return false;
            }
          }
          return true;
        }

        hasValidQuery(): boolean {
          return this.inputModel.hasValidQuery();
        }

        recordFileValidationMetric(enumValue: ComposeboxFileValidationError) {
          recordEnumerationValue(
              'ContextualSearch.File.WebUI.UploadAttemptFailure.' +
                  this.composeboxSource,
              enumValue, ComposeboxFileValidationError.MAX_VALUE + 1);
        }

        async addFileContext(files: File[]) {
          const composeboxFiles: Map<UnguessableToken, ComposeboxFile> =
              new Map();
          for (const file of files) {
            let token: UnguessableToken;
            const mimeType = getFileMimeType(file);
            try {
              const fileBuffer = await file.arrayBuffer();
              const bigBuffer: BigBuffer = {
                bytes: Array.from(new Uint8Array(fileBuffer)),
              };
              token = await this.getSearchboxHandler().addFileContext(
                  {
                    fileName: file.name,
                    imageDataUrl: null,
                    mimeType,
                    isDeletable: true,
                    selectionTime: new Date(),
                  },
                  bigBuffer);
            } catch (e) {
              const errorKey =
                  FILE_VALIDATION_ERRORS_MAP.get(e as ContextUploadErrorType) ??
                  'composeboxFileUploadFailed';
              this.errorMessage = this.i18n(errorKey);
              continue;
            }

            const attachment = ComposeboxFile.createFromFile(
                token, {name: file.name, type: mimeType},
                ContextUploadStatus.kNotUploaded, {
                  dataUrl: null,
                  objectUrl: (mimeType.includes('image') ||
                              mimeType.includes('video')) ?
                      URL.createObjectURL(file) :
                      null,
                  iconName: null,
                  supportsUnimodal: true,
                });
            composeboxFiles.set(token, attachment);
            const announcer = getAnnouncerInstance();
            announcer.announce(this.i18n('composeboxFileUploadStartedText'));
          }
          // `composeboxFiles.size` is 0 when all files failed in the try/catch
          // block above, so `ComposeboxFileValidationError.NONE` is not
          // recorded.
          if (composeboxFiles.size > 0) {
            this.attachedContext = new Map([
              ...this.attachedContext.entries(),
              ...composeboxFiles.entries(),
            ]);
            this.recordFileValidationMetric(ComposeboxFileValidationError.NONE);
            this.focusInput();
          }
        }

        addFileContextFromBrowser(
            uuid: UnguessableToken, fileInfo: SelectedFileInfo) {
          const attachment: ComposeboxFile = {
            uuid: uuid,
            name: fileInfo.fileName,
            dataUrl: fileInfo.imageDataUrl ?? null,
            objectUrl: null,
            type: fileInfo.mimeType || (fileInfo.imageDataUrl ? 'image' : ''),
            inputType: fileInfo.imageDataUrl ? InputType.kLensImage :
                                               InputType.kLensFile,
            status: fileInfo.imageDataUrl ?
                ContextUploadStatus.kUploadSuccessful :
                ContextUploadStatus.kNotUploaded,
            url: null,
            tabId: null,
            isDeletable: fileInfo.isDeletable,
            iconName: null,
            supportsUnimodal: true,
          };

          this.onFileContextAdded(attachment);
        }

        getDropTarget(): {addDroppedFiles(files: FileList): void}&HTMLElement {
          return this;
        }

        addDroppedFiles(files: FileList|null) {
          this.processFiles(files);
          recordContextAdditionMethod(
              ComposeboxContextAddedMethod.DRAG_AND_DROP,
              this.composeboxSource);
        }

        addDriveUploads(driveUploads: DriveUpload[], error?: DriveUploadError) {
          // Handle any pre-existing error passed in (e.g., from the NTP)
          if (error === DriveUploadError.kMaxFilesExceeded) {
            this.handleProcessFilesError(ProcessFilesError.MAX_FILES_EXCEEDED);
          } else if (error === DriveUploadError.kSizeLimitExceeded) {
            this.handleProcessFilesError(ProcessFilesError.FILE_TOO_LARGE);
          }

          // Add the successful files to the Composebox
          const composeboxFiles: Map<UnguessableToken, ComposeboxFile> =
              new Map();
          for (const file of driveUploads) {
            // Drive photos and videos intentionally omit visual sources
            // (`dataUrl`/`objectUrl`) so they render as file chips with Drive
            // Picker's `iconUrl` instead of fetching authenticated Drive
            // thumbnails.
            const attachment = ComposeboxFile.createFromFile(
                file.token, {name: file.fileName, type: file.mimeType},
                ContextUploadStatus.kNotUploaded, {
                  dataUrl: null,
                  objectUrl: null,
                  iconName: null,
                  supportsUnimodal: true,
                  iconUrl: file.iconUrl ?? null,
                });
            composeboxFiles.set(file.token, attachment);

            const announcer = getAnnouncerInstance();
            announcer.announce(this.i18n('composeboxFileUploadStartedText'));
          }

          if (composeboxFiles.size > 0) {
            this.attachedContext = new Map([
              ...this.attachedContext.entries(),
              ...composeboxFiles.entries(),
            ]);
            this.recordFileValidationMetric(ComposeboxFileValidationError.NONE);
            this.focusInput();
            this.showDropdown = false;
          }
        }

        private getMaxFileSizeMiB_(useImageLimit: boolean): number {
          const unitMiB = 1024 * 1024;
          const maxBytes = useImageLimit ?
              Math.min(this.maxFileSize, this.maxImageFileSize) :
              this.maxFileSize;
          return Math.floor(maxBytes / unitMiB);
        }

        shouldUseImageFileSizeLimit(
            inputType: InputType, fileType: string): boolean {
          if (this.maxImageFileSize <= 0) {
            return false;
          }
          const isHeif = isHeifImage({type: fileType});
          const isImage = inputType === InputType.kLensImage ||
              fileType.toLowerCase().startsWith('image/');
          return this.limitAllImages ? isImage : isHeif;
        }

        getProcessFilesErrorForUploadError(
            errorType: ContextUploadErrorType,
            file: {name: string, type: string}): ProcessFilesError {
          const processFilesError =
              mapUploadErrorToProcessFilesError(errorType);
          if (processFilesError === ProcessFilesError.FILE_TOO_LARGE) {
            const mimeType = getFileMimeType(file);
            if (this.shouldUseImageFileSizeLimit(
                    this.getInputType(mimeType), mimeType)) {
              return ProcessFilesError.IMAGE_TOO_LARGE;
            }
          }
          return processFilesError;
        }

        // LINT.IfChange(getValidationError)
        getValidationError(
            inputType: InputType, fileType: string, fileSize: number,
            totalCount: number, currentTypeCount: number): ProcessFilesError {
          if (this.inputState?.activeTool === ToolMode.kDeepSearch) {
            return ProcessFilesError.FILE_UPLOAD_NOT_ALLOWED;
          }

          if (this.inputState?.activeTool !== ToolMode.kUnspecified) {
            const disabledTypes = this.inputState?.disabledInputTypes || [];
            if (disabledTypes.includes(inputType)) {
              return ProcessFilesError.INVALID_TYPE;
            }
          }

          if (fileSize === 0) {
            return ProcessFilesError.FILE_EMPTY;
          }
          const useImageLimit =
              this.shouldUseImageFileSizeLimit(inputType, fileType);
          const maxFileSize = useImageLimit ?
              Math.min(this.maxFileSize, this.maxImageFileSize) :
              this.maxFileSize;
          if (fileSize > maxFileSize) {
            return useImageLimit ? ProcessFilesError.IMAGE_TOO_LARGE :
                                   ProcessFilesError.FILE_TOO_LARGE;
          }

          if (!this.isFileAllowed(fileType)) {
            return ProcessFilesError.INVALID_TYPE;
          }

          let maxTotal = this.maxFileCount;
          if (this.inputState && this.inputState.maxTotalInputs > 0) {
            maxTotal = this.inputState.maxTotalInputs;
          }

          let maxType = maxTotal;
          if (this.inputState &&
              this.inputState.maxInputsByType[inputType] !== undefined) {
            maxType = this.inputState.maxInputsByType[inputType];
          }

          if (currentTypeCount >= maxType) {
            switch (inputType) {
              case InputType.kLensImage:
                return ProcessFilesError.MAX_IMAGES_EXCEEDED;
              case InputType.kLensFile:
                return ProcessFilesError.MAX_PDFS_EXCEEDED;
              case InputType.kUnspecified:
              case InputType.kBrowserTab:
              case InputType.kDrive:
                return ProcessFilesError.MAX_FILES_EXCEEDED;
              default:
                assertNotReachedCase(inputType);
            }
          }

          if (totalCount >= maxTotal) {
            return ProcessFilesError.MAX_FILES_EXCEEDED;
          }

          return ProcessFilesError.NONE;
        }
        // LINT.ThenChange(//chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_handler.cc:ContextualSearchboxHandler_AddFileContextFromBrowser)

        processFiles(files: FileList|null) {
          if (!files || files.length === 0) {
            return;
          }
          if (this.inputState?.activeTool === ToolMode.kDeepSearch) {
            this.handleProcessFilesError(
                ProcessFilesError.FILE_UPLOAD_NOT_ALLOWED);
            return;
          }

          const filesToUpload: File[] = [];
          let errorToDisplay = ProcessFilesError.NONE;

          const counts = new Map<InputType, number>();
          counts.set(InputType.kLensImage, 0);
          counts.set(InputType.kLensFile, 0);
          counts.set(InputType.kBrowserTab, 0);

          for (const file of this.attachedContext.values()) {
            const type = this.getInputType(file.type);
            counts.set(type, (counts.get(type) || 0) + 1);
          }

          let totalCount = this.attachedContext.size;

          let maxTotal = this.maxFileCount;
          if (this.inputState && this.inputState.maxTotalInputs > 0) {
            maxTotal = this.inputState.maxTotalInputs;
          }

          if (totalCount + files.length > maxTotal) {
            errorToDisplay =
                Math.max(errorToDisplay, ProcessFilesError.MAX_FILES_EXCEEDED);
          }

          for (const file of files) {
            const fileType = getFileMimeType(file);
            const inputType = this.getInputType(fileType);
            const currentTypeCount = counts.get(inputType) || 0;
            const error = this.getValidationError(
                inputType, fileType, file.size, totalCount, currentTypeCount);

            if (error !== ProcessFilesError.NONE) {
              errorToDisplay = Math.max(errorToDisplay, error);
              continue;
            }

            filesToUpload.push(file);
            totalCount++;
            counts.set(inputType, currentTypeCount + 1);
          }

          if (filesToUpload.length > 0) {
            this.addFileContext(filesToUpload);
          }

          this.handleProcessFilesError(errorToDisplay);
        }

        getErrorMessageForUploadStatus(
            status: ContextUploadStatus, errorType: ContextUploadErrorType|null,
            file?: ComposeboxFile|null): string|null {
          if (!isContextUploadStatusTerminal(status) ||
              status === ContextUploadStatus.kUploadSuccessful ||
              status === ContextUploadStatus.kUploadReplaced) {
            return null;
          }
          switch (status) {
            case ContextUploadStatus.kValidationFailed: {
              const errorKey = (errorType !== null ?
                                    FILE_VALIDATION_ERRORS_MAP.get(errorType) :
                                    undefined) ??
                  'composeboxFileUploadValidationFailed';
              if (errorKey === 'composeboxFileUploadInvalidTooLarge') {
                const mimeType = file ? getFileMimeType(file) : '';
                const inputType =
                    file ? file.inputType : this.getInputType(mimeType);
                const useImageLimit = !!file &&
                    this.shouldUseImageFileSizeLimit(inputType, mimeType);
                return this.i18n(
                    errorKey, this.getMaxFileSizeMiB_(useImageLimit));
              }
              return this.i18n(errorKey);
            }
            case ContextUploadStatus.kUploadFailed:
              return this.i18n('composeboxFileUploadFailed');
            case ContextUploadStatus.kUploadExpired:
              return this.i18n('composeboxFileUploadExpired');
            default:
              return null;
          }
        }

        updateFileStatus(
            token: UnguessableToken, status: ContextUploadStatus,
            errorType: ContextUploadErrorType|
            null): {file: ComposeboxFile|null, errorMessage: string|null} {
          let errorMessage = null;
          let file = this.attachedContext.get(token) ?? null;
          if (file) {
            errorMessage =
                this.getErrorMessageForUploadStatus(status, errorType, file);
            if (isContextUploadStatusTerminal(status) &&
                status !== ContextUploadStatus.kUploadSuccessful) {
              if (file.objectUrl && file.objectUrl.startsWith('blob:')) {
                URL.revokeObjectURL(file.objectUrl);
              }
              this.attachedContext.delete(token);

              if (file.tabId) {
                const tabId = file.tabId;
                this.addedTabsIds =
                    new Map([...this.addedTabsIds.entries()].filter(
                        ([id, _]) => id !== tabId));
              }
              if (status === ContextUploadStatus.kUploadReplaced) {
                // Update `composebox.ts` with the status since
                // this should not return an error message for this
                // 'non-uploaded' terminal file state, meaning
                // its file status is still needed for understanding state
                // when returned and back in the context of the function
                // caller.
                file = {...file, status: status};
              }
              this.closeMenu();
              this.attachedContext = new Map([...this.attachedContext]);
            } else if (file.status !== status) {
              file = {...file, status: status};
              this.attachedContext.set(token, file);
              this.attachedContext = new Map([...this.attachedContext]);
            }
          }
          return {file, errorMessage};
        }

        /**
         * Fetches recent tab suggestions from the backend.
         * @param forceRefresh If true, forces a reload even if suggestions have
         *     already loaded. This is used when the context menu is opened or
         *     the tab strip changes while the menu is open, ensuring
         * suggestions remain fresh. If false, it serves suggestions from the
         * cache to minimize Mojo overhead.
         */
        async refreshTabSuggestions(forceRefresh: boolean = false) {
          // If a refresh is already in flight, wait for it unless a forced
          // refresh is requested, in which case queue another loop iteration.
          if (this.tabSuggestionsState === TabSuggestionsState.LOADING) {
            if (forceRefresh) {
              this.pendingTabSuggestionNeedsRefresh_ = true;
            }
            return;
          }
          if (this.tabSuggestionsState === TabSuggestionsState.LOADED &&
              !forceRefresh) {
            return;
          }
          this.tabSuggestionsState = TabSuggestionsState.LOADING;
          this.pendingTabSuggestionNeedsRefresh_ = true;
          try {
            while (this.pendingTabSuggestionNeedsRefresh_) {
              this.pendingTabSuggestionNeedsRefresh_ = false;
              const {tabs} = await this.getSearchboxHandler().getRecentTabs();
              this.recentTabId = tabs.find(t => t.recentTab)?.tabId ?? null;

              const openTabsMap = new Map(tabs.map(t => [t.tabId, t]));

              // Gather UUIDs in a temporary array to prevent modifying
              // `this.attachedContext` mid-iteration, since `deleteFile()`
              // replaces the Map reference.
              const uuidsToDelete: UnguessableToken[] = [];

              for (const [uuid, file] of this.attachedContext) {
                if (file.tabId) {
                  const freshTab = openTabsMap.get(file.tabId);
                  if (!freshTab || (file.url && file.url !== freshTab.url)) {
                    uuidsToDelete.push(uuid);
                  }
                }
              }
              for (const uuid of uuidsToDelete) {
                this.deleteFile(uuid, /*fromUserAction=*/ false);
              }

              if (this.tabDeselectionEnabled) {
                const closedOrNavigatedRestoredTabs =
                    this.aimThreadRestoredTabs.filter(tab => {
                      const currentTab = openTabsMap.get(tab.tabId);
                      return !currentTab || currentTab.url !== tab.url;
                    });
                for (const tab of closedOrNavigatedRestoredTabs) {
                  if (isValidTabId(tab.tabId)) {
                    this.getSearchboxHandler().deleteTabContext(tab.tabId);
                  }
                }
                this.aimThreadRestoredTabs =
                    this.aimThreadRestoredTabs.filter(tab => {
                      const currentTab = openTabsMap.get(tab.tabId);
                      return currentTab && currentTab.url === tab.url;
                    });
              }

              const restored = this.contextManagementInComposeboxEnabled ?
                  (this.aimThreadRestoredTabs || []) :
                  [];

              const processedRecentTabs = dedupeTabs(restored, tabs);

              this.tabSuggestions = this.getSortedTabSuggestions_([
                ...processedRecentTabs,
                ...restored,
              ]);

              if (this.inputState) {
                const {allowedInputTypes, disabledInputTypes} = this.inputState;
                if (allowedInputTypes.includes(InputType.kBrowserTab) &&
                    !disabledInputTypes.includes(InputType.kBrowserTab)) {
                  const filteredSuggestions = this.tabSuggestions;

                  if (filteredSuggestions.length > 0) {
                    recordInputTypeShown(
                        InputType.kBrowserTab, this.composeboxSource,
                        'AimPopup');
                  }
                }
              }
            }
            this.tabSuggestionsState = TabSuggestionsState.LOADED;
          } finally {
            if (this.tabSuggestionsState === TabSuggestionsState.LOADING) {
              this.tabSuggestionsState = TabSuggestionsState.NOT_STARTED;
            }
          }
        }

        onRequestTabSuggestionsLoad() {
          this.refreshTabSuggestions(/*forceRefresh=*/ true);
        }

        async onGetTabPreview(e: CustomEvent<{
          tabId: number,
          onPreviewFetched: (previewDataUrl: string) => void,
        }>) {
          const {previewDataUrl} =
              await this.getSearchboxHandler().getTabPreview(e.detail.tabId);
          e.detail.onPreviewFetched(previewDataUrl || '');
        }

        async onWaitForTabLoad(e: CustomEvent<{
          tabId: number,
          onTabLoaded: (faviconDataUrl?: string) => void,
        }>) {
          e.stopPropagation();
          try {
            const {faviconDataUrl} =
                await this.getSearchboxHandler().waitForTabFaviconLoad(
                    e.detail.tabId);
            e.detail.onTabLoaded(faviconDataUrl || undefined);
          } catch (error) {
            e.detail.onTabLoaded(undefined);
          }
        }

        voiceSearchEndCleanup() {
          this.inVoiceSearchMode = false;
          this.hasVoiceSearchError = false;
          this.animationState = GlowAnimationState.VOICE_EXITED;
          this.transcript = '';
          this.clearVoicePermissionPromptState_();
        }

        // Overridable hook called right before a transcribed voice query is
        // submitted.
        onVoiceSearchQuerySubmitted() {}

        onVoiceSearchFinalResult(e: CustomEvent<string>) {
          e.stopPropagation();
          this.voiceSearchEndCleanup();
          // Keep the transcript but do not submit while a delayed tab is
          // still being snapshotted; the user resubmits once it settles.
          if (this.hasPendingDelayedTabContext_()) {
            this.input = e.detail;
            return;
          }
          this.onVoiceSearchQuerySubmitted();
          this.input = e.detail;
          const metricName = `ContextualSearch.UserAction.SubmitVoiceQuery.${
              this.composeboxSource}`;
          recordUserAction(metricName);
          recordBoolean(metricName, true);
          this.getSearchboxHandler().submitQuery(
              e.detail, /*mouse_button=*/ 0, /*alt_key=*/ false,
              /*ctrl_key=*/ false, /*meta_key=*/ false, /*shift_key=*/ false,
              /*is_voice_search=*/ true);
          this.submitCleanup();
        }

        onVoiceSearchCancel(_e: CustomEvent<boolean>) {
          this.voiceSearchEndCleanup();
          this.receivedSpeech = false;
        }

        onVoiceSearchError(e: CustomEvent<boolean>) {
          this.hasVoiceSearchError = !e.detail;
          // Do not call `voiceSearchEndCleanup()` here since
          // error scrim should stay open, or close itself based on timer.
          // When scrim does that, it will call `onVoiceSearchCancel` in this
          // file.
        }

        shouldShowVoiceSearch(): boolean {
          return this.showVoiceSearch &&
              WindowProxy.getInstance().hasWebkitSpeechRecognition();
        }

        shouldShowVoiceSearchAnimation(): boolean {
          return !this.disableVoiceSearchAnimation &&
              this.shouldShowVoiceSearch();
        }

        shouldShowVoiceSearchAtBottom(): boolean {
          return (this.searchboxLayoutMode === 'TallBottomContext' ||
                  !this.searchboxLayoutMode) &&
              this.shouldShowVoiceSearch();
        }

        getFilteredCarouselFiles(): ComposeboxFile[] {
          // Gets the list of files to display in the file carousel.
          // When the context management flag is enabled, tabs (files with a
          // URL) are filtered out because they would be displayed as favicons
          // instead of chips.
          const filesArray = Array.from(this.attachedContext.values());
          if (this.tabFaviconChipsToCoinsEnabled) {
            return filesArray.filter(f => !f.url);
          }
          return filesArray;
        }

        getNonTabFileNum(): number {
          return this.inputModel.getNonTabFileNum();
        }

        // Returns all attached tabs in composebox.
        getSharedTabs(): TabInfo[] {
          // Shared tabs are built from attached files, which carry the upload
          // state; also pull the live page loading state from the latest tab
          // suggestions.
          const suggestions =
              new Map(this.tabSuggestions.map(tab => [tab.tabId, tab]));
          return this.inputModel.getSharedTabs().map(tab => {
            return {
              ...tab,
              isLoading: tab.isLoading ||
                  (suggestions.get(tab.tabId)?.isLoading ?? false),
            };
          });
        }

        hasTabs(): boolean {
          return this.inputModel.hasTabs();
        }

        hasNonTabFiles(): boolean {
          return this.inputModel.hasNonTabFiles();
        }

        shouldHideDropdown(): boolean {
          return !this.showDropdown || !this.dropdownNeeded;
        }

        shouldShowDivider(): boolean {
          if (this.tabFaviconChipsToCoinsEnabled && this.hasTabs()) {
            if (!this.hasNonTabFiles()) {
              return false;
            }
          }
          return this.showDropdown &&
              (this.showFileCarousel || this.shouldShowSubmitButton() ||
               this.inToolMode);
        }

        shouldShowSubmitButton(): boolean {
          return this.searchboxNextEnabled && this.submitEnabled;
        }

        shouldDisableFileInputs(): boolean {
          return !this.contextMenuEnabled || !this.showMenuOnClick;
        }

        computeCancelButtonTitle(): string {
          return this.input.trim().length > 0 || this.hasFiles() ?
              this.i18n('composeboxCancelButtonTitleInput') :
              this.i18n('composeboxCancelButtonTitle');
        }

        computeShowDropdown() {
          // Don't show dropdown if there's multiple files or Smart Tab Sharing
          // is active (since relevant tabs will be attached on submit).
          // Autocomplete is still queried when typing so the verbatim match is
          // populated for submission.
          if (this.hasMultipleFiles()) {
            return false;
          }

          // Don't show dropdown if there's no results.
          if (!this.result?.matches.length) {
            return false;
          }

          // Don't show dropdown if there's only verbatim match.
          if (this.result?.matches.length === 1 &&
              this.result?.matches[0]?.allowedToBeDefaultMatch) {
            return false;
          }

          // Do not show dropdown if there's an error scrim.
          if (this.errorMessage !== '') {
            return false;
          }

          // Do not show dropdown if there's an image and contextual image
          // suggestions are disabled.
          if (!this.enableImageContextualSuggestions && this.hasImageFiles()) {
            return false;
          }

          if (this.showTypedSuggest && this.lastQueriedInput.trim()) {
            // Do not show the dropdown for multiline input or if only the
            // verbatim match is present (we always expect a verbatim match for
            // typed suggest, so we ensure the length of the matches is >1).
            if (this.getInputElement().inputElement.scrollHeight <= 48 &&
                this.result?.matches.length > 1) {
              return true;
            }
          }

          // lastQueriedInput is used here since the input changes based on
          // the selected match. If typed suggest is not enabled and input is
          // used, the dropdown will hide if the user keys down over zps
          // matches.
          return this.showZps && !this.lastQueriedInput;
        }
      }

      return ComposeboxEmbedderMixin;
    };

export interface ComposeboxEmbedderMixinInterface extends I18nMixinLitInterface,
                                                          DragAndDropHost {
  dragAndDropHandler: DragAndDropHandler;
  getDropTarget(): {addDroppedFiles(files: FileList): void}&HTMLElement;
  suggestInventory: SuggestInventory|null;
  submitting: boolean;
  addedTabsIds: Map<number, UnguessableToken>;
  aimThreadRestoredTabs: TabInfo[];
  animationState: GlowAnimationState;
  disableCaretColorAnimation: boolean;
  disableVoiceSearchAnimation: boolean;
  isDraggingFile: boolean;
  enableImageContextualSuggestions: boolean;
  smartComposeEnabled: boolean;
  smartTabSharingActive: boolean;
  smartTabSharingVisible: boolean;
  contextManagementInComposeboxEnabled: boolean;
  composeboxContextMenuTooltipsEnabled: boolean;
  composeboxSkillsEnabled: boolean;
  contextMenuDescriptionEnabled: boolean;
  showContextMenuDescription: boolean;
  showMenuOnClick: boolean;
  unboundedMenuEnabled: boolean;
  browserTabContextAdded: boolean;
  readonly pendingUploads: Set<UnguessableToken>;
  earlyTerminalUploads: Map<UnguessableToken, ContextUploadStatus>;
  dragAndDropEnabled: boolean;
  composeboxSource: string;
  maxFileCount: number;
  maxFileSize: number;
  maxImageFileSize: number;
  limitAllImages: boolean;
  recentTabId: number|null;
  attachmentFileTypes: string[];
  imageFileTypes: string[];
  queryZpsOnLoad: boolean;
  closeOnEscape: boolean;
  clearAllInputsWhenSubmittingQuery: boolean;
  hasCachedSubmittedTabsThisTurn: boolean;
  contextMenuOpened: boolean;
  keepMenuOpenOnTabSelect: boolean;
  eventTracker: EventTracker;
  errorMessage: string;
  attachedContext: Map<UnguessableToken, ComposeboxFile>;
  files: Map<UnguessableToken, ComposeboxFile>;
  input: string;
  inputPlaceholder: string;
  inputState: InputState|null;
  canSubmitFilesAndInput: boolean;
  contextMenuEnabled: boolean;
  fileUploadsComplete: boolean;
  hasAllowedInputs: boolean;
  inToolMode: boolean;
  inVoiceSearchMode: boolean;
  maxSuggestions: number|null;
  receivedSpeech: boolean;
  result: AutocompleteResult|null;
  shareTabsFlyoutOpen: boolean;
  suggestionActivityEnabled: boolean;
  searchboxLayoutMode: string;
  isOblongShape: boolean;
  searchboxNextEnabled: boolean;
  selectedMatch: AutocompleteMatch|null;
  selectedMatchIndex: number;
  showDropdown: boolean;
  dropdownNeeded: boolean;
  richImageSuggestionsEnabled: boolean;
  showFileCarousel: boolean;
  showZps: boolean;
  showVoiceSearch: boolean;
  smartComposeInlineHint: string;
  smartComposeStats: SmartComposeStats;
  state: ComposeboxState|null;
  submitEnabled: boolean;
  submitButtonIconType: SubmitButtonIconType;
  tabSuggestions: TabInfo[];
  tabSuggestionsState: TabSuggestionsState;
  tabDeselectionEnabled: boolean;
  tabStateUnificationEnabled: boolean;
  transcript: string;
  composeboxNoFlickerSuggestionsFix: boolean;
  searchboxListenerIds: number[];
  showTypedSuggest: boolean;
  tabFaviconChipsToCoinsEnabled: boolean;
  activeQueryId: number;
  lastQueriedInput: string;
  haveReceivedSynchronousAutocompleteResponse: boolean;
  lensSendRawFileMediaTypesEnabled: boolean;
  hasVoiceSearchError: boolean;
  isVoicePermissionPromptOpen: boolean;
  isListening: boolean;
  voiceSearchCoherenceEnabled: boolean;
  energyEffectEnabled: boolean;
  energyEffectAnimationEnabled: boolean;
  dynamicAimFulfillmentEnabled: boolean;
  willFulfillInAim: boolean;
  updateComplete: Promise<boolean>;
  onSmartTabSharingDeactivated(): void;
  clearContextForSmartTabSharingActive(): void;
  clearManualTabs(excludedUuid?: UnguessableToken): void;

  // Embedder-provided methods for DOM and Mojo access
  updateInputPlaceholder(): void;
  deleteFile(uuidToDelete: UnguessableToken, fromUserAction?: boolean):
      ComposeboxFile|null;
  deleteFileContext(uuidToDelete: UnguessableToken, fromUserAction?: boolean):
      void;
  closeMenu(): void;
  closeComposebox(afterSubmit?: boolean): void;
  submitQuery(e?: KeyboardEvent|MouseEvent): void;
  cacheSubmittedTabs(): void;
  submitCleanup(): void;
  getInputElement(): ComposeboxInputElement;
  getDropdownElement(): ComposeboxDropdownElement;
  getActiveElement(): Element|null;
  getPageHandler(): PageHandlerRemote;
  getSearchboxCallbackRouter(): SearchboxPageCallbackRouter;
  getSearchboxHandler(): SearchboxPageHandlerRemote;
  getContextEntrypointElement(): ContextualEntrypointButtonElement
      |ContextualEntrypointAndMenuElement|null;
  getLensButtonElement(): HTMLElement|null;
  getFileInputsElement(): ComposeboxFileInputsElement|null;
  shouldHandleSuggestionFuseboxActions(): boolean;
  shouldWaitForDelayedTabContext(): boolean;
  addTabContextHandleCallback(
      tabUpload: TabUpload,
      onBeforeUpdateFiles?: (attachment: ComposeboxFile) => void):
      Promise<ComposeboxFile|null>;
  getFilteredCarouselFiles(): ComposeboxFile[];
  getNonTabFileNum(): number;
  getSharedTabs(): TabInfo[];
  shouldShowSuggestionActivityLink(): boolean;
  onLinkClicked(e: CustomEvent<{event: Event}>): void;

  // Common event handlers
  onContextMenuContainerMousedown(e: FocusEvent): void;
  onContextMenuContainerClick(e: MouseEvent): void;
  onDeleteTabContext(e: CustomEvent<{tabId: number, fromUserAction?: boolean}>):
      void;
  onShareTabsFlyoutOpenChanged(e: CustomEvent<{open: boolean}>): void;
  onAddTabContext(e: CustomEvent<{
    id: number,
    title: string,
    url: Url,
    delayUpload: boolean,
    origin: TabAttachmentSource,
  }>): void;
  onContextMenuClosed(): Promise<void>;
  keepMenuOpenForMultiSelection(): Promise<void>;
  handleFuseboxAction(request: ComposeboxFuseboxActionRequest): Promise<void>;
  onContextMenuOpened(): void;
  onRequestTabSuggestionsLoad(): void;
  onVoiceSearchButtonClick(): void;
  onVoiceSearchStarted(): void;
  onVoicePermissionChanged(e: CustomEvent<VoicePermissionPromptState>): void;
  onFileContextAdded(file: ComposeboxFile): void;
  addFileContextForTesting(file: ComposeboxFile): void;
  voiceSearchEndCleanup(): void;
  onVoiceSearchQuerySubmitted(): void;
  onVoiceSearchFinalResult(e: CustomEvent<string>): void;
  onVoiceSearchCancel(e: CustomEvent<boolean>): void;
  onVoiceSearchError(e: CustomEvent<boolean>): void;
  shouldShowVoiceSearch(): boolean;
  shouldShowVoiceSearchAnimation(): boolean;
  shouldShowVoiceSearchAtBottom(): boolean;
  onTranscriptUpdate(e: CustomEvent<string>): void;
  onSpeechReceived(): void;
  onDismissErrorScrim(): void;
  onSelectedMatchIndexChanged(e: CustomEvent<{value: number}>): void;
  onMatchClick(
      e: CustomEvent<{ctrlKey: boolean, metaKey: boolean, shiftKey: boolean}>):
      void;
  onMatchFocusin(e: CustomEvent<{index: number}>): void;
  onInputStateChanged(inputState: InputState): void;
  onAutocompleteResultChanged(_result: AutocompleteResult): void;
  maybeCarryOverPreviousMatches(result: AutocompleteResult): void;
  onContextualInputStatusChanged(
      token: UnguessableToken, status: ContextUploadStatus,
      errorType: ContextUploadErrorType|null): void;
  onInputInput(e: CustomEvent<Event>): void;
  onClearSmartCompose(): void;
  onInputFocusin(): void;
  onRecordingStopped(e: CustomEvent<string>): void;
  onKeydown(e: KeyboardEvent): void;
  handleEscapeKeyLogic(): void;
  isTogglingOff(tool: number): boolean;
  onToolClick(e: CustomEvent<{toolMode: number}>): void;
  handleToolClick(tool: number, allowToggleOff?: boolean): void;
  handleToolModeUpdate(newTool: number, isSetByAim?: boolean): void;
  onModelClick(e: CustomEvent<{model: number}>): void;
  selectToolMode(tool: number): void;
  selectModelMode(model: number): void;
  onContextMenuEntrypointClick(e?: CustomEvent<{
    anchorRect?: {x: number, y: number, width: number, height: number},
  }>): void;
  onOpenImageUpload(e?: Event): void;
  onOpenFileUpload(e?: Event): void;
  onOpenDriveUpload(): void;
  onSmartTabSharingActiveChanged(e: CustomEvent<{active: boolean}>): void;
  onFileChange(e: CustomEvent<{files: FileList}>): void;
  onPaste(event: ClipboardEvent): void;
  onCancelClick(): void;
  onSubmitFocusin(): void;
  onSubmitClick(e: MouseEvent|KeyboardEvent): void;
  getAimButtonMode(): AimButtonMode;
  isAimButtonDisabled(): boolean;
  onAimButtonFocusin(): void;
  onAimButtonClick(e: CustomEvent<KeyboardEvent|MouseEvent>): void;
  onDeleteFile(
      e: CustomEvent<{uuid: UnguessableToken, fromUserAction?: boolean}>): void;

  // Common helper methods
  focusInput(): void;
  hasContent(ignoreAutoTab?: boolean): boolean;
  clearInput(): void;
  clearAllInputs(
      querySubmitted: boolean, shouldBlockAutoSuggestedTabs: boolean): void;
  handleProcessFilesError(error: ProcessFilesError): void;
  shouldUseImageFileSizeLimit(inputType: InputType, fileType: string): boolean;
  getProcessFilesErrorForUploadError(errorType: ContextUploadErrorType, file: {
    name: string,
    type: string,
  }): ProcessFilesError;
  getValidationError(
      inputType: InputType, fileType: string, fileSize: number,
      totalCount: number, currentTypeCount: number): ProcessFilesError;
  isFileAllowed(fileType: string): boolean;
  isMimeTypeAllowed(mimeType: string, allowedTypes: string[]): boolean;
  getInputType(type: string): InputType;
  resetModes(): void;
  shouldResetRestoredTabs(querySubmitted?: boolean): boolean;
  resetRestoredTabs(): void;
  setDefaultModel(): void;
  resetToolsAndModels(): void;
  closeDropdown(): void;
  hasImageFiles(): boolean;
  hasMatches(): boolean;
  selectFirstMatch(): void;
  readonly inputModel: ComposeboxInputModel;
  hasFiles(): boolean;
  hasMultipleFiles(): boolean;
  hasTabs(): boolean;
  hasNonTabFiles(): boolean;
  resetSmartComposeStats(): void;
  resetSession(): void;
  queryAutocomplete(clearMatches: boolean, inputMethod?: InputMethod): void;
  clearAutocompleteMatches(): void;
  computeSubmitEnabled(): boolean;
  computeFileUploadsComplete(): boolean;
  hasValidQuery(): boolean;
  recordFileValidationMetric(enumValue: ComposeboxFileValidationError): void;
  addFileContext(files: File[]): Promise<void>;
  addFileContextFromBrowser(uuid: UnguessableToken, fileInfo: SelectedFileInfo):
      void;
  addDroppedFiles(files: FileList|null): void;
  addDriveUploads(driveUploads: DriveUpload[], error?: DriveUploadError): void;
  processFiles(files: FileList|null): void;
  getErrorMessageForUploadStatus(
      status: ContextUploadStatus,
      errorType: ContextUploadErrorType|null): string|null;
  updateFileStatus(
      token: UnguessableToken, status: ContextUploadStatus,
      errorType: ContextUploadErrorType|
      null): {file: ComposeboxFile|null, errorMessage: string|null};
  refreshTabSuggestions(forceRefresh?: boolean): Promise<void>;
  onGetTabPreview(e: CustomEvent<{
    tabId: number,
    onPreviewFetched: (previewDataUrl: string) => void,
  }>): Promise<void>;
  onWaitForTabLoad(e: CustomEvent<{
    tabId: number,
    onTabLoaded: (faviconDataUrl?: string) => void,
  }>): Promise<void>;
  shouldHideDropdown(): boolean;
  shouldShowDivider(): boolean;
  shouldShowSubmitButton(): boolean;
  computeShowDropdown(): boolean;
  shouldDisableFileInputs(): boolean;
  computeCancelButtonTitle(): string;
  computeVoiceSearchCoherenceEnabled(): boolean;
  updateState(state: Partial<ComposeboxState>): Promise<void>;
}
