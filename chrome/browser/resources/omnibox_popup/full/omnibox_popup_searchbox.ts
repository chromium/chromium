// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_components/searchbox/searchbox_dropdown.js';
import '//resources/cr_components/searchbox/searchbox_input.js';
import '//resources/cr_components/searchbox/searchbox_compose_button.js';
import 'chrome://omnibox-popup.top-chrome/shared/omnibox_popup_contextual_entrypoint.js';

import type {ComposeboxLensSearchElement} from '//resources/cr_components/composebox/composebox_lens_search.js';
import type {ContextualEntrypointAndMenuElement} from '//resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import type {CurrentTabChipElement} from '//resources/cr_components/composebox/current_tab_chip.js';
import {KeywordModeEntryMethod} from '//resources/cr_components/searchbox/keyword_mode_manager.js';
import {SearchboxBrowserProxy} from '//resources/cr_components/searchbox/searchbox_browser_proxy.js';
import type {ComposeClickEventDetail, SearchboxComposeButtonElement} from '//resources/cr_components/searchbox/searchbox_compose_button.js';
import type {SearchboxDropdownElement} from '//resources/cr_components/searchbox/searchbox_dropdown.js';
import type {SearchboxInputElement} from '//resources/cr_components/searchbox/searchbox_input.js';
import {kDefaultSelection} from '//resources/cr_components/searchbox/searchbox_match.js';
import type {SearchboxMixinInterface} from '//resources/cr_components/searchbox/searchbox_mixin.js';
import {ControlKeyState, SearchboxMixin} from '//resources/cr_components/searchbox/searchbox_mixin.js';
import {selectionIsNativelySupported, selectionsEqual} from '//resources/cr_components/searchbox/searchbox_selection_mixin.js';
import {afterNextPaint, markOnce, sanitizeTextForPaste, stripJavascriptSchemas} from '//resources/cr_components/searchbox/utils.js';
import {I18nMixinLit} from '//resources/cr_elements/i18n_mixin_lit.js';
import {WebUiListenerMixinLit} from '//resources/cr_elements/web_ui_listener_mixin_lit.js';
import {assertNotReachedCase} from '//resources/js/assert.js';
import {EventTracker} from '//resources/js/event_tracker.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {isMac} from '//resources/js/platform.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import {SelectionLineState} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {AutocompleteMatch, AutocompleteResult, OmniboxPopupSelection, PageCallbackRouter as SearchboxPageCallbackRouter, PageHandlerInterface as SearchboxPageHandlerInterface, SelectionDirection, SelectionStep, UrlEmphasis} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {Url} from '//resources/mojo/url/mojom/url.mojom-webui.js';
import {browserProxyFactory, MatchesUpdate, OmniboxEscapeAction, PlaceholderType} from 'chrome://omnibox-popup.top-chrome/shared/omnibox_popup.mojom-webui.js';
import type {OmniboxInputState, PageCallbackRouter as PopupPageCallbackRouter, PageHandlerInterface as PopupPageHandlerInterface} from 'chrome://omnibox-popup.top-chrome/shared/omnibox_popup.mojom-webui.js';
import type {OmniboxPopupContextualEntrypointElement} from 'chrome://omnibox-popup.top-chrome/shared/omnibox_popup_contextual_entrypoint.js';
import type {OmniboxPopupContextualEntrypointButtonElement} from 'chrome://omnibox-popup.top-chrome/shared/omnibox_popup_contextual_entrypoint_button.js';

import {LatencyJourneyRecorder} from './latency_journey_recorder.js';
import {getCss} from './omnibox_popup_searchbox.css.js';
import {getHtml} from './omnibox_popup_searchbox.html.js';
import {TextfieldModel} from './textfield_model.js';
import type {SelectionRange} from './textfield_model.js';

/**
 * Focus actions deferred when `document.visibilityState` is hidden.
 * - FOCUS: Focus only (set by `onSetInputState_` where `selectRange()` handles
 * selection separately).
 * - FOCUS_AND_SELECT: Focus and select all text (set by `onSetFocus_` when
 * refocusing).
 */
enum DeferredFocusAction {
  FOCUS,
  FOCUS_AND_SELECT,
}

/**
 * 675px ~= 449px (--cr-realbox-primary-side-min-width) * 1.5 + some margin.
 */
const canShowSecondarySideMediaQueryList =
    window.matchMedia('(min-width: 675px)');

function isNtpUrl(url: string): boolean {
  if (!url) {
    return true;
  }
  return url.startsWith('chrome://newtab') ||
      url.startsWith('chrome://new-tab-page') ||
      url.startsWith('chrome-search://local-ntp');
}

/**
 * Minimum distance (in pixels) moved to differentiate dragging from clicking.
 * Matches Blink's native drag threshold.
 */
const DRAG_THRESHOLD_PX = 3;

/**
 * The URL that the browser passes to a page in place of a dragged URL that the
 * page may not request, e.g. a "javascript:" URL. See `content::kBlockedURL`.
 */
const BLOCKED_URL = 'about:blank#blocked';

/**
 * Matches characters that RTL text may lay out left-to-right: digits, and
 * letters of scripts other than Arabic and Hebrew (e.g. an English word).
 */
const LTR_RUN_CHARACTER = /\p{Nd}|[^\P{L}\p{Script=Arabic}\p{Script=Hebrew}]/u;

/**
 * Sequences of whitespace as `base::IsUnicodeWhitespace()` defines it. Unlike
 * `\s`, that includes U+0085 and excludes U+FEFF.
 */
const WHITESPACE_SEQUENCES =
    /[\t-\r \u0085\u00a0\u1680\u2000-\u200a\u2028\u2029\u202f\u205f\u3000]+/g;

/**
 * Like `base::CollapseWhitespace(text, true)`, removes leading and trailing
 * whitespace and whitespace sequences that contain a line break, and reduces
 * every other whitespace sequence to a single space.
 */
function collapseWhitespace(text: string): string {
  return text.replace(WHITESPACE_SEQUENCES, (sequence, offset: number) => {
    const isAtEdge = offset === 0 || offset + sequence.length === text.length;
    return isAtEdge || /[\n\r]/.test(sequence) ? '' : ' ';
  });
}

/**
 * Returns the text that a drop of `dataTransfer`, dragged from outside the
 * input, sets in the input, or null if the drag has neither a URL nor text
 * (e.g. files). Like `OmniboxViewViews::PerformDrop()`, that's the first URL
 * of the drag, or else its text with its whitespace collapsed, in both cases
 * without any "javascript:" scheme, so that it can't be run from the omnibox.
 */
function getTextToDrop(dataTransfer: DataTransfer|null): string|null {
  if (!dataTransfer) {
    return null;
  }
  // The first URL of 'text/uri-list'. For a URL that the browser blocked, use
  // the text of the drag, which for a link is its URL.
  const url = dataTransfer.getData('URL');
  if (url && url !== BLOCKED_URL) {
    return stripJavascriptSchemas(url);
  }
  // The whitespace is collapsed first, since removing a line break can form a
  // "javascript:" scheme.
  const text = dataTransfer.getData('text/plain');
  return text ? stripJavascriptSchemas(collapseWhitespace(text)) : null;
}

/**
 * Returns the URL that `text` stands for if it's an HTTP(S) URL on the host of
 * `pageUrl`, the HTTP(S) URL of the page, and an empty string otherwise. The
 * URL has the scheme of the page if `text` has none.
 *
 * This stands in for the browser's `AutocompleteClassifier`, which
 * `omnibox::AdjustTextForCopy()` gets such a URL from: the page has to write
 * the data of a drag during `dragstart`, so it can't ask the browser then.
 * Parsing the text of a URL gives the same URL as classifying it. Unlike the
 * classifier, this also takes a host without a dot for a URL if the user
 * hasn't typed that host before. And it leaves out a URL with a username or a
 * password, as text with another scheme parses as one, e.g.
 * "mailto:user@example.com".
 */
function getUrlOnHostOfPage(text: string, pageUrl: string): string {
  const page = URL.parse(pageUrl);
  if (!page || !['http:', 'https:'].includes(page.protocol)) {
    return '';
  }
  text = text.trim();
  const url = URL.parse(
      /^https?:\/\//i.test(text) ? text : `${page.protocol}//${text}`);
  if (!url || url.hostname !== page.hostname || url.username || url.password) {
    return '';
  }
  return url.href;
}

/**
 * The longest time (in milliseconds) that the collapsed focus ring is hidden
 * while waiting for the zero-prefix suggestions that focusing queried (see
 * `zpsPending_`). Covers the round trip to the browser when the suggestions
 * are ready right away, so that the ring doesn't flash before the dropdown
 * opens, but still shows the ring soon if they're slow, like the Views
 * omnibox does while it waits for suggestions.
 */
export const ZPS_PENDING_MAX_FOCUS_RING_DELAY_MS = 150;

export interface AimButtonConfig {
  text: string;
  title: string;
  a11yLabel: string;
  icon: string;
}

interface UnboundedElement extends HTMLElement {
  showUnboundedElement(): Promise<void>;
  hideUnboundedElement(): Promise<void>;
}

export interface OmniboxPopupSearchboxElement {
  $: {
    composeButton: SearchboxComposeButtonElement,
    input: SearchboxInputElement,
    inputWrapper: HTMLElement,
    matches: SearchboxDropdownElement,
  };
}

// TODO(crbug.com/497883783): Move I18nMixinLit to SearchboxMixin.
const OmniboxPopupSearchboxElementBase =
    SearchboxMixin(I18nMixinLit(WebUiListenerMixinLit(CrLitElement)));

export class OmniboxPopupSearchboxElement extends
    OmniboxPopupSearchboxElementBase implements SearchboxMixinInterface {
  override get isAimButtonVisible(): boolean {
    return this.aimButtonVisible_;
  }

  protected isVirtualFocusEnabled_(): boolean {
    return this.virtualFocusEnabled;
  }

  static get is() {
    return 'omnibox-popup-searchbox';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      virtualFocusEnabled: {
        type: Boolean,
      },
      omniboxPopupDebugEnabled_: {
        type: Boolean,
        reflect: true,
      },
      searchboxChromeRefreshTheming: {
        type: Boolean,
        reflect: true,
      },
      searchboxSteadyStateShadow: {
        type: Boolean,
        reflect: true,
      },
      searchboxIcon_: {type: String},
      /**
       * The default search engine placeholder text, e.g. "Ask Google or type a
       * URL", which the Views omnibox shows while it is empty and blurred.
       */
      dsePlaceholderText_: {type: String},
      /**
       * Whether the AIM button has DOM focus, e.g. after tabbing to it from the
       * empty input. The input shows `dsePlaceholderText_` only then, like the
       * Views omnibox does when the AIM button takes focus. Otherwise the
       * placeholder stays empty, so it doesn't flicker on tab switches
       * (b/504669677).
       */
      aimButtonFocused_: {type: Boolean},
      /**
       * The AIM hint, e.g. "Press tab then enter to ask AI Mode". Empty unless
       * the browser returned it for the current focus session.
       */
      aimHintText_: {type: String},
      searchboxVoiceSearchEnabled_: {
        type: Boolean,
        reflect: true,
      },
      searchboxLensSearchEnabled_: {
        type: Boolean,
        reflect: true,
      },
      useWebkitSearchIcons_: {
        type: Boolean,
        reflect: true,
      },
      /**
       * Whether this page, rather than the Views frame, paints the popup's
       * drop shadow. See `omnibox::kOmniboxFullWebUIShadow`.
       */
      webuiShadowEnabled_: {
        type: Boolean,
        reflect: true,
      },
      persistentAimButtonEnabled_: {
        type: Boolean,
        reflect: true,
      },
      multiLineEnabled: {
        type: Boolean,
        reflect: true,
      },
      searchboxDynamicColorScheme_: {
        type: Boolean,
        reflect: true,
      },
      hasUserInput_: {
        type: Boolean,
      },
      aimButtonVisible_: {
        type: Boolean,
        reflect: true,
      },
      aimButtonConfig_: {
        type: Object,
      },
      /**
       * Whether the secondary side can be shown based on the feature state and
       * the width available to the dropdown.
       */
      canShowSecondarySide: {
        type: Boolean,
        reflect: true,
      },
      /**
       * Whether the secondary side is currently available to be shown.
       */
      hasSecondarySide: {
        type: Boolean,
        reflect: true,
      },
      /**
       * Whether the input has selection or not. Used when the widget loses
       * activation but should still show the selection,
       */
      hasInputSelection_: {
        type: Boolean,
        reflect: true,
      },
      /**
       * Whether the input has focus or not. Used when the widget loses
       * activation but should still show the focus ring.
       */
      isLogicallyFocused_: {
        type: Boolean,
        reflect: true,
      },
      /**
       * Whether focusing the omnibox started a zero-prefix suggestion query
       * whose first results haven't arrived yet. Hides the collapsed focus
       * ring meanwhile, for at most `ZPS_PENDING_MAX_FOCUS_RING_DELAY_MS`, so
       * that it doesn't flash before the dropdown opens.
       */
      zpsPending_: {
        type: Boolean,
        reflect: true,
      },
      userInputInProgress_: {
        type: Boolean,
      },
      fullUrl_: {
        type: String,
      },
      permanentDisplayText_: {
        type: String,
      },
      aimButtonIconOnly_: {
        type: Boolean,
        reflect: true,
      },
      isLensSearchEligible_: {
        type: Boolean,
      },
      textInputType_: {
        type: String,
      },
      unboundedSupported_: {
        type: Boolean,
        reflect: true,
      },
    };
  }

  override accessor virtualFocusEnabled: boolean = true;

  accessor canShowSecondarySide: boolean =
      canShowSecondarySideMediaQueryList.matches;
  accessor hasSecondarySide: boolean = false;
  accessor isLogicallyFocused_: boolean = false;
  // TODO(b/580945750): Consider sending the first, synchronous zero-prefix
  // suggestions with `SetInputState`/`SetFocus` from C++, so that the timer
  // and the extra Mojo round trip can be dropped.
  accessor zpsPending_: boolean = false;
  accessor isLensSearchEligible_: boolean = false;
  accessor hasInputSelection_: boolean = false;
  accessor searchboxChromeRefreshTheming: boolean =
      loadTimeData.getBoolean('searchboxCr23Theming');
  accessor searchboxSteadyStateShadow: boolean =
      loadTimeData.getBoolean('searchboxCr23SteadyStateShadow');
  accessor omniboxPopupDebugEnabled_: boolean =
      loadTimeData.getBoolean('omniboxPopupDebugEnabled');
  protected readonly omniboxDogfoodFeedbackEnabled_: boolean =
      loadTimeData.getBoolean('omniboxDogfoodFeedbackEnabled');
  protected accessor searchboxIcon_: string =
      loadTimeData.getString('searchboxDefaultIcon');
  private accessor dsePlaceholderText_: string = '';
  private accessor aimButtonFocused_: boolean = false;
  private accessor aimHintText_: string = '';
  // The current focus session's request for `aimHintText_`, if any.
  private aimHintRequest_: Promise<{hint: string}>|null = null;
  // The Views omnibox's accessible name and placeholder.
  protected readonly inputAccessibleName_: string =
      loadTimeData.getString('omniboxAccessibleName');
  protected readonly inputAccessiblePlaceholder_: string =
      loadTimeData.getString('omniboxAccessiblePlaceholder');
  protected accessor searchboxVoiceSearchEnabled_: boolean =
      loadTimeData.getBoolean('searchboxVoiceSearch');
  protected accessor searchboxLensSearchEnabled_: boolean =
      loadTimeData.getBoolean('searchboxLensSearch');
  private isComposeboxChipEnabled_: boolean =
      loadTimeData.getBoolean('composeboxShowChip');
  protected accessor useWebkitSearchIcons_: boolean = false;
  override accessor multiLineEnabled: boolean =
      loadTimeData.getBoolean('searchboxMultiline');
  protected accessor webuiShadowEnabled_: boolean =
      loadTimeData.getBoolean('omniboxFullWebUIShadowEnabled');
  protected accessor persistentAimButtonEnabled_: boolean =
      loadTimeData.getBoolean('composeboxPersistentAimButton');
  protected accessor searchboxDynamicColorScheme_: boolean =
      loadTimeData.getBoolean('searchboxDynamicColorScheme');
  protected readonly searchboxDynamicAnimation_: boolean =
      loadTimeData.getBoolean('searchboxDynamicAnimation');
  protected accessor hasUserInput_: boolean = false;
  protected accessor aimButtonVisible_: boolean = false;
  protected accessor unboundedSupported_: boolean =
      loadTimeData.getBoolean('useUnbounded') &&
      'showUnboundedElement' in HTMLElement.prototype;
  protected accessor aimButtonConfig_: AimButtonConfig = {
    text: '',
    title: '',
    a11yLabel: '',
    icon: '',
  };

  private getContextualEntrypoint_(): OmniboxPopupContextualEntrypointElement
      |null {
    return this.shadowRoot
        .querySelector<OmniboxPopupContextualEntrypointElement>(
            'omnibox-popup-contextual-entrypoint');
  }

  override get showContextEntrypoint(): boolean {
    const entrypoint = this.getContextualEntrypoint_();
    return entrypoint ? entrypoint.showContextEntrypoint : false;
  }

  get showContextualChip(): boolean {
    const entrypoint = this.getContextualEntrypoint_();
    return entrypoint ? entrypoint.showContextualChip : false;
  }

  get showLensSearchIcon(): boolean {
    const entrypoint = this.getContextualEntrypoint_();
    return entrypoint ? entrypoint.showLensSearchIcon : false;
  }

  private eventTracker_ = new EventTracker();
  private searchboxPageHandler_: SearchboxPageHandlerInterface;
  private searchboxCallbackRouter_: SearchboxPageCallbackRouter;
  private popupCallbackRouter_: PopupPageCallbackRouter;
  private popupPageHandler_: PopupPageHandlerInterface;
  private listenerIds_: number[] = [];
  private popupListenerIds_: number[] = [];
  // Sequence number of the current content state received from C++.
  private currentSequenceNum_: number = 0;
  // Tab ID associated with the current input state.
  private tabId_: number = 0;
  // True if the user has modified the text in the input field (e.g., typed or
  // deleted characters), as opposed to displaying permanent text set from C++.
  private accessor userInputInProgress_: boolean = false;
  // Stores the last selected autocomplete match while user input is in
  // progress. Preserved across popup closures on blur or tab switch so the
  // searchbox icon does not fall back to the default icon while editing.
  private lastSelectedMatch_: AutocompleteMatch|null = null;
  private accessor fullUrl_: string = '';
  private accessor permanentDisplayText_: string = '';
  // The URL to drag when all of the unedited permanent text is dragged out of
  // the input, or empty if there is none. Unlike `fullUrl_`, which is formatted
  // for display, e.g. without "http://", this is the URL of the page itself.
  // Other dragged text can stand for a URL on its host. See `getUrlToDrag_()`.
  private dragUrl_: string = '';
  protected accessor aimButtonIconOnly_: boolean = false;
  // Set by the browser, like the Views omnibox's text input type.
  protected accessor textInputType_: 'url'|'search' = 'search';
  // True during an active IME (Input Method Editor) text composition session.
  // Used to suppress intermediate selection updates until composition finishes,
  // and to end the composition before showing another tab's text.
  private isComposing_: boolean = false;
  // True if the user has typed directly into the WebUI DOM input element since
  // the last `onSetInputState_` invocation.
  private hasDirectUserDomInput_: boolean = false;
  // True once `SetInputState` has arrived for the current popup show. Gates
  // `onSearchboxInputTextUpdated_` so keystrokes that race the first
  // `SetInputState` are buffered via `hasDirectUserDomInput_` instead of
  // querying autocomplete with partial text.
  //
  // Set only on `SetInputState` and reset only on `ClearPopup`.
  // `SetFocus(false)` must not reset it, the popup can stay open across a blur,
  // and refocus arrives as `SetFocus(true)` with no new `SetInputState`
  // (b/565453332).
  private hasReceivedInitialInputState_: boolean = false;
  private fullUrlShown_: boolean = false;
  // True when the user text changed without rerunning autocomplete (e.g.
  // accepting additional text). While true, returning to match 0 must not
  // reapply the cached default match's stale `inlineAutocompletion`,
  // `additionalText`, or `urlEmphasis`.
  private suppressDefaultMatchAutocompletion_: boolean = false;
  private urlEmphasis_: UrlEmphasis|null = null;
  private unelidedUrlEmphasis_: UrlEmphasis|null = null;
  // TODO(b/504669677): Replace `deferredFocusAction_` with
  // an actual handshake, to give more control of when focusing happens, instead
  // of relying on deferred focus/selectall.
  // Stores pending focus action if focus arrives while document is hidden.
  private deferredFocusAction_: DeferredFocusAction|null = null;
  // Records the latency journeys that the browser sends with input states,
  // once the Lit renders of their states are done.
  private latencyJourneyRecorder_: LatencyJourneyRecorder =
      new LatencyJourneyRecorder(
          () =>
              Promise.all([this.updateComplete, this.$.input.updateComplete]));
  // Captured mouse coordinates when mouse button is pressed.
  private clientXAtMouseDown_: number = 0;
  private clientYAtMouseDown_: number = 0;
  // If true, the entire text will be selected on mouse release (if no drag
  // occurred).
  private selectAllOnMouseRelease_: boolean = false;
  // If true, on mouse release, the caret will be placed at the release point
  // (unless the selection changed during the press) and the elided URL will be
  // unelided, keeping the caret (or selection) on the same characters.
  private unelideOnMouseRelease_: boolean = false;
  // If true, zero-prefix suggestions will be queried on mouse release (if no
  // drag occurred). A drag or a multi-click (e.g. double-click) selection never
  // queries zero-prefix suggestions.
  private queryZpsOnMouseRelease_: boolean = false;
  // True if the last single click queried zero-prefix suggestions. If that
  // click turns out to be the first click of a multi-click, the query is
  // cancelled.
  private clickQueriedZps_: boolean = false;
  // The input's text and selected range when the user started dragging the
  // selected text, until the drag ends. A drop of that drag back into the input
  // is handled by `onInputDrop_()`.
  private textDrag_: {text: string, selection: SelectionRange}|null = null;
  // Ends `zpsPending_` after `ZPS_PENDING_MAX_FOCUS_RING_DELAY_MS`.
  private zpsPendingTimeoutId_: number|null = null;
  private textfieldModel_: TextfieldModel = new TextfieldModel();
  // Stores the input text prior to the latest edit or selection change event.
  // Paired with `lastInputSelection_` to compute character diffs and offsets
  // for `textfieldModel_`.
  private lastInputText_: string = '';
  // Stores the selection range prior to the latest edit or selection change
  // event. Paired with `lastInputText_` to determine cursor placement and
  // selection replacements for `textfieldModel_`. Not updated while composing,
  // so that it's the selection that an IME composition replaced once it ends.
  private lastInputSelection_: SelectionRange = {start: 0, end: 0};
  // True while an undo or redo operation (`undo_()` / `redo_()`) is actively
  // executing. Used to suppress recording spurious history edits when input
  // text updates programmatically during undo/redo execution.
  private isUndoRedo_: boolean = false;
  // Observes resize events on `#inputWrapper` to evaluate AIM button
  // expanded/collapsed state.
  private inputResizeObserver_: ResizeObserver|null = null;
  // Cached width of the AIM button in its expanded state (when rendered as
  // on-screen pixels).
  private expandedAimButtonWidth_: number = 0;
  // Cached Canvas 2D context used to measure text width.
  private canvasContext_: CanvasRenderingContext2D|null = null;
  // Cached font style string of input element for text width measurement.
  // NOTE: This is used to avoid repeated calls to `window.getComputedStyle()`
  // which normally triggers layout flushes.
  private inputFontStyle_: string = '';

  constructor() {
    super();
    const searchboxBrowserProxy = SearchboxBrowserProxy.getInstance();
    this.searchboxPageHandler_ = searchboxBrowserProxy.handler;
    this.searchboxCallbackRouter_ = searchboxBrowserProxy.callbackRouter;
    const popupBrowserProxy = browserProxyFactory.getInstance();
    this.popupCallbackRouter_ = popupBrowserProxy.callbackRouter;
    this.popupPageHandler_ = popupBrowserProxy.handler;
  }

  private updateLayoutConstants_() {
    if (!loadTimeData.valueExists('alignmentInsetTop')) {
      return;
    }
    // Shared layout constants and fonts come from layout_constants_v0.css,
    // linked in omnibox_popup_full.html.
    this.style.setProperty(
        '--alignment-inset-top',
        `${loadTimeData.getInteger('alignmentInsetTop')}px`);
    this.style.setProperty(
        '--alignment-inset-horizontal',
        `${loadTimeData.getInteger('alignmentInsetHorizontal')}px`);
    this.style.setProperty(
        '--alignment-inset-bottom',
        `${loadTimeData.getInteger('alignmentInsetBottom')}px`);
  }

  override connectedCallback() {
    super.connectedCallback();
    this.updateLayoutConstants_();
    // TODO(crbug.com/497883783): Move autocompleteResultChangedListenerId_
    // property to SearchboxMixin.
    this.listenerIds_ = [
      this.searchboxCallbackRouter_.autocompleteResultChanged.addListener(
          this.onAutocompleteResultChanged.bind(this)),
      this.searchboxCallbackRouter_.setAimButtonVisible.addListener(
          (visible: boolean) => {
            this.aimButtonVisible_ = visible;
            this.updateAimButtonCollapse_();
          }),
      this.searchboxCallbackRouter_.setAimButtonConfig.addListener(
          (text: string, tooltip: string, a11yLabel: string, iconUrl: Url) => {
            this.aimButtonConfig_ = {
              text,
              title: tooltip,
              a11yLabel,
              icon: iconUrl,
            };
          }),
      this.searchboxCallbackRouter_.updateLensSearchEligibility.addListener(
          (eligible: boolean) => {
            this.isLensSearchEligible_ = eligible;
            if (this.isComposeboxChipEnabled_) {
              this.updateDropdownVisibility();
            }
          }),
    ];
    this.popupListenerIds_ = [
      this.popupCallbackRouter_.setInputState.addListener(
          this.onSetInputState_.bind(this)),
      this.popupCallbackRouter_.setPrefersUrlInput.addListener(
          (prefersUrlInput: boolean) => {
            this.textInputType_ = prefersUrlInput ? 'url' : 'search';
          }),
      this.popupCallbackRouter_.setFocus.addListener(
          this.onSetFocus_.bind(this)),
      this.popupCallbackRouter_.focusSearchWithDefaultSearchEngineKeywordMode
          .addListener(
              this.onFocusSearchWithDefaultSearchEngineKeywordMode_.bind(this)),
      this.popupCallbackRouter_.clearAutocompleteMatches.addListener(
          this.clearAutocompleteMatches.bind(this)),
      this.popupCallbackRouter_.clearPopup.addListener(
          this.onClearPopup_.bind(this)),
      this.popupCallbackRouter_.setDefaultSearchProvider.addListener(
          (defaultIconPath: string, placeholderType: PlaceholderType,
           searchEngineName: string) => {
            this.searchboxIcon_ = defaultIconPath;
            this.dsePlaceholderText_ = this.computeDsePlaceholderText_(
                placeholderType, searchEngineName);
          }),
    ];
    this.eventTracker_.add(
        document, 'selectionchange', this.onSelectionChanged_.bind(this));
    this.eventTracker_.add(
        document, 'visibilitychange', this.onVisibilityChange_.bind(this));
    // `latencyJourneyRecorder_` follows the document's focus with these events
    // rather than `document.hasFocus()` (see its `documentFocused_`).
    this.eventTracker_.add(
        window, 'focus',
        () => this.latencyJourneyRecorder_.onDocumentFocusChanged(true));
    this.eventTracker_.add(
        window, 'blur',
        () => this.latencyJourneyRecorder_.onDocumentFocusChanged(false));
    this.eventTracker_.add(
        this.$.input, 'beforeinput', this.onBeforeInput_.bind(this));
    // TODO(b/522957982): Establish closer IME parity with the native Views
    // Omnibox (e.g., render inline autocompletion in a separate overlaid span
    // rather than modifying input value during active composition).
    this.eventTracker_.add(this.$.input, 'compositionstart', () => {
      this.isComposing_ = true;
      // Record the composition against the text the user sees (see
      // `recordComposition_()`).
      this.syncTextfieldModelWithInput_(this.lastInputText_);
    });
    this.eventTracker_.add(this.$.input, 'compositionend', () => {
      this.isComposing_ = false;
      this.recordComposition_();
      this.onSelectionChanged_();
    });

    this.inputResizeObserver_ = new ResizeObserver(() => {
      this.updateAimButtonCollapse_();
    });
    this.inputResizeObserver_.observe(this.$.inputWrapper);

    this.eventTracker_.add(document, 'mousemove', this.onMouseMove_.bind(this));
    this.eventTracker_.add(
        document, 'pointerdown', this.onDocumentPointerdown_.bind(this),
        /*capture=*/ true);
    this.eventTracker_.add(document, 'mouseup', this.onMouseUp_.bind(this));
    this.eventTracker_.add(document, 'dragstart', this.onDragStart_.bind(this));
    this.eventTracker_.add(document, 'dragend', this.onDragEnd_.bind(this));
    this.eventTracker_.add(this.$.input, 'drop', this.onInputDrop_.bind(this));

    this.eventTracker_.add(
        canShowSecondarySideMediaQueryList, 'change',
        this.onCanShowSecondarySideChanged_.bind(this));

    // Request initial native state in case C++ synced before WebUI connected
    // (e.g., if WebUI preloading is disabled).
    this.popupPageHandler_.requestInputState();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.setZpsPending_(false);
    this.inputResizeObserver_?.disconnect();
    this.listenerIds_.forEach(
        id => this.searchboxCallbackRouter_.removeListener(id));
    this.listenerIds_ = [];
    this.popupListenerIds_.forEach(
        id => this.popupCallbackRouter_.removeListener(id));
    this.popupListenerIds_ = [];
    this.eventTracker_.removeAll();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (this.selectedMatch) {
      this.lastSelectedMatch_ = this.selectedMatch;
    } else if (!this.result && !this.hasUserInput_) {
      this.lastSelectedMatch_ = null;
    }

    if (changedProperties.has('searchboxChromeRefreshTheming')) {
      this.useWebkitSearchIcons_ = this.searchboxChromeRefreshTheming;
    }
  }

  getContextualEntrypointButton(): OmniboxPopupContextualEntrypointButtonElement
      |ContextualEntrypointAndMenuElement|null {
    const entrypoint = this.getContextualEntrypoint_();
    return entrypoint ? entrypoint.getContextEntrypointElement() : null;
  }

  getContextualChipElement(): (CurrentTabChipElement|
                               ComposeboxLensSearchElement)|null {
    const entrypoint = this.getContextualEntrypoint_();
    return entrypoint ? entrypoint.getContextualChipElement() : null;
  }

  isContextualChipVirtualFocused(): boolean {
    return this.showContextualChip &&
        this.selection.state ===
        SelectionLineState.kFocusedButtonContextualChip;
  }

  getLensSearchIconElement(): ComposeboxLensSearchElement|null {
    const entrypoint = this.getContextualEntrypoint_();
    return entrypoint ? entrypoint.getLensSearchIconElement() : null;
  }

  isLensSearchVirtualFocused(): boolean {
    return this.showLensSearchIcon &&
        this.selection.state === SelectionLineState.kFocusedButtonLensSearch;
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    this.maybeRequestAimHint_();

    if (changedProperties.has('selection')) {
      // Guard against transient out-of-bounds indices when autocomplete
      // results are being cleared or updated asynchronously. The backend will
      // be synced once the new valid results are rendered.
      if (this.selection.line !== -1 &&
          (!this.result || !this.result.matches ||
           this.selection.line >= this.result.matches.length)) {
        return;
      }
      this.searchboxPageHandler_.setPopupSelection(
          selectionIsNativelySupported(this.selection) ? this.selection :
                                                         kDefaultSelection);

      // Virtual focus changes are narrated via `getSelectionA11yLabel()`, so
      // these buttons must not announce themselves too.
      const entrypoint = this.getContextualEntrypointButton();
      if (entrypoint) {
        if ('announcesVirtualFocus' in entrypoint) {
          entrypoint.announcesVirtualFocus = false;
        }
        entrypoint.hasVirtualFocus = this.isContextEntrypointVirtualFocused();
      }

      const contextualChip = this.getContextualChipElement();
      if (contextualChip) {
        if ('announcesVirtualFocus' in contextualChip) {
          contextualChip.announcesVirtualFocus = false;
        }
        contextualChip.hasVirtualFocus = this.isContextualChipVirtualFocused();
      }

      const lensIcon = this.getLensSearchIconElement();
      if (lensIcon) {
        lensIcon.announcesVirtualFocus = false;
        lensIcon.hasVirtualFocus = this.isLensSearchVirtualFocused();
      }
    }

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedProperties.has('selection') ||
        changedProperties.has('selectedMatch') ||
        changedProperties.has('result') ||
        changedPrivateProperties.has('aimButtonVisible_')) {
      this.updateAimButtonCollapse_();
    }

    if (changedProperties.has('dropdownIsVisible')) {
      this.updateUnboundedWindow_();
    }
  }

  override shouldAppendDotComOnCtrlEnter(): boolean {
    return true;
  }

  override shouldPreserveSelectionOnMatchDeletion(): boolean {
    return true;
  }

  /**
   * Results without matches (e.g. after moving the window stops autocomplete)
   * don't change what the user typed, so keep the inline autocompletion the
   * input shows if it's the previous results' default match, e.g.
   * "exa[mple.com]" for the results for "exa". One left over from older results
   * (e.g. while the user types its next character) is still removed.
   */
  override shouldKeepInlineAutocompletionWithoutMatches(
      previousResult: AutocompleteResult|null): boolean {
    const input = this.getInputElement().lastInput();
    return !!input.inline && previousResult?.input === input.text &&
        previousResult.matches[0]?.inlineAutocompletion === input.inline;
  }

  override shouldTabWaitForResults(): boolean {
    return true;
  }

  override isBackgroundTabNavigation(e: KeyboardEvent|MouseEvent): boolean {
    // Duplicate logic from
    // `searchbox::ComputeOpenDispositionFromModifiersAndLogToUma()` to
    // determine if a background tab is opened.
    return (e.altKey && e.shiftKey) || (e.metaKey && !e.shiftKey);
  }

  // Keep DOM focus in `#input` on mouse presses over non-input popup controls
  // (top-row buttons and contextual entrypoint controls) so a press cannot
  // strand DOM focus off `#input` and bypass virtual-focus key handling, while
  // leaving clicks and programmatic `Tab` focus intact.
  protected onNonInputMousedown_(e: MouseEvent) {
    e.preventDefault();
  }

  protected onDebugClick_() {
    this.popupPageHandler_.openDevTools();
  }

  protected onDogfoodFeedbackClick_() {
    this.popupPageHandler_.openDogfoodFeedback();
  }

  focusInput() {
    this.$.input.focus();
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

  override getTabId(): number|null {
    return this.tabId_ || null;
  }

  override pageHandler(): SearchboxPageHandlerInterface {
    return this.searchboxPageHandler_;
  }

  override openContextMenu(): void {
    this.getContextualEntrypoint_()?.openContextMenu();
  }

  // Closing the WebUI menu moves focus to its entrypoint. Move it back to the
  // input, where the omnibox handles typing, Tab and Escape, as it stays with
  // the native menu. The selection stays on the entrypoint.
  protected onContextMenuClosed_() {
    // Hiding the popup also closes the menu; don't focus the hidden popup.
    if (document.visibilityState === 'visible') {
      this.$.input.focus();
    }
  }

  override getSelectionA11yLabel(
      match: AutocompleteMatch|null, selection: OmniboxPopupSelection): string {
    switch (selection.state) {
      case SelectionLineState.kFocusedButtonContextEntrypoint:
        return this.getContextualEntrypointButton()?.getA11yLabel() || '';
      case SelectionLineState.kFocusedButtonContextualChip:
        return this.getContextualChipElement()?.getA11yLabel() || '';
      case SelectionLineState.kFocusedButtonLensSearch:
        return this.showLensSearchIcon ? this.i18n('lensSearchHint') : '';
      case SelectionLineState.kNormal:
      case SelectionLineState.kKeywordMode:
      case SelectionLineState.kFocusedButtonAction:
      case SelectionLineState.kFocusedButtonRemoveSuggestion:
      case SelectionLineState.kFocusedButtonAim:
      case SelectionLineState.kCtrlEnter:
      case SelectionLineState.kFocusedButtonVoiceSearch:
      case SelectionLineState.kFocusedButtonProfile:
        return super.getSelectionA11yLabel(match, selection);
      default:
        assertNotReachedCase(selection.state);
    }
  }

  override handleVirtualFocusEnter(e: KeyboardEvent): boolean {
    if (this.isContextualChipVirtualFocused()) {
      e.preventDefault();
      const entrypoint = this.getContextualEntrypoint_();
      if (entrypoint) {
        entrypoint.onContextualChipClick();
      }
      return true;
    }
    if (this.isLensSearchVirtualFocused()) {
      e.preventDefault();
      this.pageHandler().openLensSearch();
      return true;
    }
    return super.handleVirtualFocusEnter(e);
  }

  override getAvailableSelections(result: AutocompleteResult|null):
      OmniboxPopupSelection[] {
    const available = super.getAvailableSelections(result);
    if (!result || available.length === 0) {
      return available;
    }
    if (this.showContextualChip) {
      available.push({
        line: -1,
        state: SelectionLineState.kFocusedButtonContextualChip,
        actionIndex: 0,
      });
    }
    if (this.showLensSearchIcon) {
      available.push({
        line: -1,
        state: SelectionLineState.kFocusedButtonLensSearch,
        actionIndex: 0,
      });
    }
    return available;
  }

  override stepCyclesSelection(
      _result: AutocompleteResult|null, _from: OmniboxPopupSelection,
      _direction: SelectionDirection, _step: SelectionStep): boolean {
    // In Omnibox, cycle within the popup matches rather than exiting.
    return false;
  }

  /**
   * Determines whether the dropdown should be visible. Besides matches, it can
   * show:
   * - Contextual chips, because this chip mode suppresses the "Ask Google
   *   about this page" header.
   * - The "+" button if available, which is the case when the AI Mode button
   *   is present. The browser decides this in `showPopupWithoutMatches`.
   * TODO(crbug.com/555355466): Clean up contextual chip visibility logic.
   */
  override shouldDropdownBeVisible(): boolean {
    const hasContextualChips =
        this.isComposeboxChipEnabled_ && this.isLensSearchEligible_;
    return this.hasMatches() || hasContextualChips ||
        !!this.result?.showPopupWithoutMatches;
  }

  /**
   * Dispatches an autocomplete query to the browser process via Mojo.
   *
   * Overridden to record a performance mark when an autocomplete query is
   * dispatched over Mojo while the dropdown is closed.
   */
  override queryAutocomplete(
      input: string, preventInlineAutocomplete: boolean,
      isOnFocus: boolean): void {
    this.suppressDefaultMatchAutocompletion_ = false;
    if (!this.dropdownIsVisible) {
      performance.mark('OmniboxPopupSearchboxElement::queryAutocomplete');
    }
    super.queryAutocomplete(input, preventInlineAutocomplete, isOnFocus);
  }

  override shouldApplyDefaultMatchAutocompletion(): boolean {
    return !this.suppressDefaultMatchAutocompletion_;
  }

  /**
   * Overridden to stop waiting for zero-prefix suggestions, whose results are
   * now ignored.
   */
  override clearAutocompleteMatches(): void {
    super.clearAutocompleteMatches();
    this.suppressDefaultMatchAutocompletion_ = false;
    this.setZpsPending_(false);
  }

  /**
   * Sets `zpsPending_`. The wait it starts ends after at most
   * `ZPS_PENDING_MAX_FOCUS_RING_DELAY_MS`, so that slow suggestions don't leave
   * the focused omnibox without a focus ring. Setting it again while it's set
   * doesn't extend the wait.
   */
  private setZpsPending_(pending: boolean) {
    this.zpsPending_ = pending;
    if (!pending) {
      if (this.zpsPendingTimeoutId_ !== null) {
        clearTimeout(this.zpsPendingTimeoutId_);
        this.zpsPendingTimeoutId_ = null;
      }
      return;
    }
    if (this.zpsPendingTimeoutId_ === null) {
      this.zpsPendingTimeoutId_ = setTimeout(() => {
        this.zpsPendingTimeoutId_ = null;
        this.zpsPending_ = false;
      }, ZPS_PENDING_MAX_FOCUS_RING_DELAY_MS);
    }
  }

  /**
   * Handles autocomplete results received from the browser process via Mojo.
   *
   * Overridden to record performance marks when match results are received
   * over IPC and when they have finished painting to the screen.
   */
  // TODO(crbug.com/553005514): Extract performance marks and `afterNextPaint`
  // logic tracking into a dedicated PerformanceTracker helper class / util.
  override async onAutocompleteResultChanged(result: AutocompleteResult):
      Promise<void> {
    if (this.isAutocompleteResultStale(result)) {
      return;
    }
    // Any fresh result, even one without matches, ends the wait for the
    // zero-prefix suggestions. If the dropdown stays closed (e.g. without
    // matches), the collapsed focus ring then shows.
    this.setZpsPending_(false);
    // Snapshot visibility BEFORE applying results. `super` will mutate
    // `this.dropdownIsVisible` to true if matches are present, so capturing
    // this upfront is the only way to detect a closed -> open transition.
    const wasDropdownVisible = this.dropdownIsVisible;

    performance.mark(
        'OmniboxPopupSearchboxElement::onAutocompleteResultChanged:ResultsReceived');
    await super.onAutocompleteResultChanged(result);
    this.updateUrlEmphasisFromMatch_();

    // If these results didn't produce a visible dropdown (ex: 0 matches),
    // don't schedule paint or emit marks.
    if (!this.dropdownIsVisible) {
      return;
    }

    // True if this specific result transitioned the dropdown from closed to
    // open (as opposed to updating results in an already opened dropdown).
    const isPopupNewlyOpened = !wasDropdownVisible;

    afterNextPaint(() => {
      // Abort if a newer query superseded this result or if the dropdown was
      // closed (ex: Escape pressed) before this frame finished painting.
      if (this.isAutocompleteResultStale(result) || !this.dropdownIsVisible) {
        return;
      }
      // Mark when the popup first appears on screen.
      if (isPopupNewlyOpened) {
        performance.mark(
            'OmniboxPopupSearchboxElement::onAutocompleteResultChanged:PopupOpened');
      }
      // Mark the visual presentation of matches for this query.
      performance.mark(
          'OmniboxPopupSearchboxElement::onAutocompleteResultChanged:ResultsRendered');
    });
  }

  /**
   * Returns true if `value` should be treated as a cleared input, i.e. the
   * dropdown should show no typed suggestions and the backend should be told
   * the draft was cleared. Empty text while in keyword mode is NOT a cleared
   * input: the keyword is still active and an empty query should show
   * keyword-scoped zero-suggest, so the dropdown must stay open.
   */
  private isInputCleared_(value: string): boolean {
    return !value.trim() && !this.keywordModeManager.isInKeywordMode;
  }

  /**
   * Queries autocomplete for the empty input after a user edit (e.g. deleting,
   * cutting or undoing typed text) leaves a cleared input (see
   * `isInputCleared_()`), like `OmniboxEditModel::UpdateInput()` does for the
   * Views omnibox. Whitespace-only input is queried as empty. The result
   * usually has no matches, but the dropdown can still show the "+" button.
   */
  private queryAutocompleteForClearedInput_() {
    // Like `onSearchboxInputTextUpdated_()` does for other text, don't query
    // before the initial input state arrives.
    if (!this.hasReceivedInitialInputState_) {
      this.clearAutocompleteMatches();
      return;
    }
    this.queryAutocomplete(
        '', /*preventInlineAutocomplete=*/ false, /*isOnFocus=*/ false);
  }

  protected shouldShowVoiceLens_(isEnabled: boolean): boolean {
    if (!isEnabled) {
      return false;
    }

    if (!this.isInputEmpty()) {
      return false;
    }

    return true;
  }

  //========================================================================
  // Event handlers
  //========================================================================

  override onInputFocusChanged(
      e: CustomEvent<{value: string, isOnFocus: boolean}>) {
    // Don't populate results if the user edited the input.
    if (this.userInputInProgress_ || this.isChromeScheme_()) {
      return;
    }

    // Unlike other searchboxes where emptiness indicates an unedited input,
    // this searchbox may contain prepopulated text (e.g., the page's URL).
    // Therefore, explicitly set `isOnFocus` to true for all focus queries.
    e.detail.isOnFocus = true;
    super.onInputFocusChanged(e);
  }

  protected onInputMousedown_(e: MouseEvent) {
    const wasUnfocused = this.shadowRoot?.activeElement !== this.$.input;
    const input = this.getInputElement().inputElement;
    const hasSelection = input.selectionStart !== input.selectionEnd;

    // A right-click should only open the context menu: keep the current
    // selection and elided URL, matching Views omnibox. On Mac, Blink's
    // context menu selects the word under the pointer (native behavior), so
    // only guard when there is an active selection. If the input was unfocused
    // focus it and select all text first. Blink still dispatches the
    // `contextmenu` event.
    if (e.button === 2 && (wasUnfocused || hasSelection || !isMac)) {
      if (wasUnfocused) {
        this.$.input.focus();
        this.getInputElement().select();
      }
      e.preventDefault();
      return;
    }

    // If the full url is currently selected, a second mouse click should
    // show the full url.
    this.unelideOnMouseRelease_ = false;
    if (e.button === 0 && e.detail < 2 && !wasUnfocused &&
        e.composedPath().includes(input) && this.isElidedUrlAllSelected_()) {
      // Uneliding now would shift the text (e.g. prepend "https://") before
      // Blink hit-tests the click, dropping the caret at the raw mouse position
      // in the unelided text. Instead, matching `OmniboxViewViews`, leave the
      // selection intact on press, so that dragging can still drag-and-drop
      // the selected URL, and only place the caret and unelide on release (see
      // `onMouseUp_()`).
      this.unelideOnMouseRelease_ = true;
    } else if (e.composedPath().includes(input)) {
      // Only a press on the input itself deselects: Blink then places the
      // caret at the click position. A press elsewhere in the row (e.g. on the
      // icon) leaves the selection as is (`OmniboxFullAppElement` prevents its
      // default action), so uneliding would leave the selection on the wrong
      // characters of the unelided URL, which the next keystroke would
      // replace.
      this.showFullUrlOnDeselect_();
    }

    // Multi-clicks (e.g. double-click word select) should let Blink handle
    // selection without being overwritten on mouseup.
    if (e.detail >= 2) {
      this.selectAllOnMouseRelease_ = false;
      // A multi-click selection never queries zero-prefix suggestions. If the
      // first click of this multi-click queried them, stop that query and
      // ignore its late results so that they do not open the dropdown. Matches
      // that have already arrived are kept rather than cleared, so that the
      // dropdown does not flash open and closed.
      this.queryZpsOnMouseRelease_ = false;
      if (this.clickQueriedZps_) {
        this.clickQueriedZps_ = false;
        this.activeQueryId = -1;
        this.pageHandler().stopAutocomplete(/*clearResult=*/ false);
      }
      // If a range is currently selected (e.g., from the first click of a
      // double click selecting all text on mouse release), Blink's
      // SelectionController ignores double-click word selection because
      // Selection().IsRange() is true. Collapse the selection so Blink performs
      // native word selection at the click coordinates. Blink only does so for
      // presses on the input, so leave the selection for others (e.g. on the
      // icon).
      if (e.composedPath().includes(input) &&
          input.selectionStart !== input.selectionEnd) {
        this.getInputElement().setSelectionRange(0, 0);
      }
      return;
    }
    this.clickQueriedZps_ = false;

    if (e.button === 0) {
      this.clientXAtMouseDown_ = e.clientX;
      this.clientYAtMouseDown_ = e.clientY;
    }

    // If nothing is selected, a mouse click should select all the text
    // if the input is not already focused (i.e. focusing on omnibox).
    if (!this.dropdownIsVisible && wasUnfocused && e.button === 0) {
      if (input.selectionStart === input.selectionEnd) {
        this.selectAllOnMouseRelease_ = true;
      }
    }
    // Like the native omnibox, only a click that focuses the input (or one on
    // an empty input, e.g. on the New Tab Page) queries zero-prefix
    // suggestions. A click in the already focused input (e.g. after a drag
    // selection was handed off from the location bar) only places the caret,
    // showing the full URL if it was elided.
    //
    // Defer the query to mouse release, so that a drag selection does not
    // query them.
    this.queryZpsOnMouseRelease_ = e.button === 0 &&
        e.composedPath().includes(input) && (wasUnfocused || !input.value);
  }

  private onDocumentPointerdown_(e: PointerEvent) {
    if (!this.unboundedSupported_) {
      return;
    }
    // TODO(crbug.com/585623146): Remove once presses in the unbounded window's
    // shadow pass through to the browser.
    // While #inputWrapper is unbounded, Blink hit-tests the whole unbounded
    // window, so a mouse or touch press in its shadow (outside of
    // #inputWrapper) targets the document instead of passing through to the
    // browser. Close the dropdown like a press outside of the window would.
    if (!this.dropdownIsVisible ||
        !this.$.inputWrapper.matches(':unbounded') ||
        e.composedPath().includes(this.$.inputWrapper)) {
      return;
    }
    // Keep focus in the input: canceling `pointerdown` makes Blink skip the
    // focus change (and the compatibility `mousedown`). Otherwise Blink clears
    // focus with a null `relatedTarget`, which `onInputWrapperFocusout()`
    // leaves to C++ as focus moving to native UI, so the omnibox would look
    // focused but not be.
    e.preventDefault();
    this.clearAutocompleteMatches();
  }

  private onMouseMove_(e: MouseEvent) {
    // Only track drag distance while the primary (left) mouse button is held.
    if ((this.selectAllOnMouseRelease_ || this.queryZpsOnMouseRelease_) &&
        (e.buttons & 1) !== 0) {
      const dx = Math.abs(e.clientX - this.clientXAtMouseDown_);
      const dy = Math.abs(e.clientY - this.clientYAtMouseDown_);
      if (dx > DRAG_THRESHOLD_PX || dy > DRAG_THRESHOLD_PX) {
        this.selectAllOnMouseRelease_ = false;
        this.queryZpsOnMouseRelease_ = false;
      }
    }
  }

  private onMouseUp_(e: MouseEvent) {
    // A click that highlighted part of the text (e.g. a drag within the drag
    // threshold) neither selects all the text nor queries zero-prefix
    // suggestions, like `OmniboxViewViews::OnMouseDragged()`. Check this before
    // selecting all the text, which would replace the partial selection.
    const hasPartialSelection = this.hasPartialSelection_();
    // Defer selecting all text to mouseup so that Blink finishes native
    // pointer/caret placement before we apply the full selection, preventing
    // the selection from being collapsed on mouse release.
    if (this.shadowRoot?.activeElement === this.$.input &&
        this.selectAllOnMouseRelease_ && e.button === 0 &&
        !hasPartialSelection) {
      this.getInputElement().select();
    }
    // Query zero-prefix suggestions for a click.
    if (this.queryZpsOnMouseRelease_ && e.button === 0 &&
        !hasPartialSelection) {
      const input = this.getInputElement().inputElement;
      this.clickQueriedZps_ = !this.userInputInProgress_ &&
          !this.isChromeScheme_() && !this.dropdownIsVisible;
      this.onInputFocusChanged(new CustomEvent('input-focus-changed', {
        detail: {value: input.value, isOnFocus: !input.value},
      }));
    }
    this.selectAllOnMouseRelease_ = false;
    this.queryZpsOnMouseRelease_ = false;

    if (this.shadowRoot?.activeElement === this.$.input &&
        this.unelideOnMouseRelease_ && e.button === 0) {
      this.placeCaretAtMouseRelease_(e);
      this.unelideAndUpdateSelection_();
    }
    this.unelideOnMouseRelease_ = false;
  }

  /**
   * If all the text is still selected, i.e. the press landed inside the
   * selection, collapses the selection to a caret at the character under the
   * release point, matching `views::SelectionController::OnMouseReleased()`.
   * Blink would only do this after the `mouseup` event has been dispatched,
   * too late to then unelide. Also, unlike Views, Blink does not place the
   * caret if the pointer moved at all between press and release.
   */
  private placeCaretAtMouseRelease_(e: MouseEvent) {
    const input = this.getInputElement().inputElement;
    if (input.selectionStart !== 0 ||
        input.selectionEnd !== input.value.length) {
      return;
    }
    // Clamp the point to the input, like Views does for releases outside the
    // textfield, so it hit-tests the input's text. Both
    // `getBoundingClientRect()` and `caretPositionFromPoint()` need an
    // up-to-date layout, but this runs only once per such click, when layout is
    // usually already clean (Blink updates it after `mouseup` anyway to
    // hit-test the release).
    const rect = input.getBoundingClientRect();
    const x = Math.min(Math.max(e.clientX, rect.left), rect.right - 1);
    const y = rect.top + rect.height / 2;
    const position = document.caretPositionFromPoint(
        x, y, {shadowRoots: [input.getRootNode() as ShadowRoot]});
    if (position?.offsetNode !== input) {
      return;
    }
    input.setSelectionRange(position.offset, position.offset);
  }

  /**
   * Returns true if the input has a non-empty selection that does not span all
   * of its text.
   */
  private hasPartialSelection_(): boolean {
    const input = this.getInputElement().inputElement;
    const start = input.selectionStart ?? 0;
    const end = input.selectionEnd ?? 0;
    return start !== end && Math.abs(end - start) !== input.value.length;
  }

  private onDragStart_(e: DragEvent) {
    // Blink does not dispatch `mouseup` after a drag, so cancel what the press
    // that started the drag would have done on release. E.g. a press inside
    // the selected elided URL that turns into a drag-and-drop should leave the
    // URL elided.
    this.selectAllOnMouseRelease_ = false;
    this.queryZpsOnMouseRelease_ = false;
    this.unelideOnMouseRelease_ = false;

    const input = this.getInputElement().inputElement;
    const start = input.selectionStart ?? 0;
    const end = input.selectionEnd ?? 0;
    if (!e.composedPath().includes(input) || start === end) {
      return;
    }
    this.textDrag_ = {
      text: input.value,
      selection: {start: Math.min(start, end), end: Math.max(start, end)},
    };
    if (e.dataTransfer) {
      const url = this.getUrlToDrag_();
      if (url) {
        e.dataTransfer.setData('text/plain', url);
        e.dataTransfer.setData('text/uri-list', url);
      }
      // Like the native omnibox, allow both copying and moving the text, and
      // also linking to a URL.
      e.dataTransfer.effectAllowed = url ? 'all' : 'copyMove';
    }
    // Like `OmniboxViewViews::OnMouseDragged()`, close the dropdown, since the
    // user may want to drop the text on something that it covers.
    this.clearAutocompleteMatches();
  }

  /**
   * Returns the URL to drag in place of the selected text, or an empty string
   * to drag the text itself. Like `OmniboxViewViews::OnWriteDragData()`, if all
   * of the unedited text is selected, that's the URL of the page rather than
   * the text shown for it, which may be elided. For any other selection that
   * starts at the start of the text, it's the URL that the selected text
   * stands for, if that URL is on the host of the page.
   */
  private getUrlToDrag_(): string {
    if (this.isPermanentTextAllSelected_()) {
      return this.dragUrl_;
    }
    const input = this.getInputElement().inputElement;
    if (input.selectionStart !== 0) {
      return '';
    }
    return getUrlOnHostOfPage(
        input.value.substring(0, input.selectionEnd ?? 0), this.dragUrl_);
  }

  private onDragEnd_() {
    this.textDrag_ = null;
  }

  /**
   * Handles a drop of the text dragged out of the input back into it, like
   * `views::Textfield::DropDraggedText()`: moves the text to where it's
   * dropped, or copies it there if the copy modifier is held, as a single
   * undoable edit, and puts the caret after the dropped text rather than
   * selecting it. Drops of anything else are handled by
   * `onDropFromOutside_()`.
   */
  private onInputDrop_(e: DragEvent) {
    const drag = this.textDrag_;
    if (!drag) {
      this.onDropFromOutside_(e);
      return;
    }
    const input = this.getInputElement().inputElement;
    if (input.value !== drag.text) {
      return;
    }
    const caretPosition = document.caretPositionFromPoint(
        e.clientX, e.clientY,
        {shadowRoots: [input.getRootNode() as ShadowRoot]});
    if (caretPosition?.offsetNode !== input) {
      return;
    }
    e.preventDefault();

    const {start, end} = drag.selection;
    const draggedText = drag.text.substring(start, end);
    let position = caretPosition.offset;
    // Like Blink, use the platform's copy modifier.
    const isCopy = isMac ? e.altKey : e.ctrlKey;
    if (!isCopy) {
      // Account for the removal of the dragged text before the drop position.
      position -= Math.max(0, Math.min(position, end) - start);
      if (position === start) {
        // Moving the text to where it is leaves it as is.
        input.setSelectionRange(end, end);
        return;
      }
    }
    this.syncTextfieldModelWithInput_(drag.text);
    if (isCopy) {
      this.textfieldModel_.selectRange({start: position, end: position});
      this.textfieldModel_.insertText(draggedText);
    } else {
      this.textfieldModel_.selectRange({start, end});
      this.textfieldModel_.deletePrimarySelectionAndInsertTextAt(
          draggedText, position);
    }

    const newValue = this.textfieldModel_.text;
    const cursorPos = this.textfieldModel_.getCursorPosition();
    this.lastInputText_ = newValue;
    this.lastInputSelection_ = this.textfieldModel_.selection;
    this.updateEditHistoryState_();

    this.userInputInProgress_ = true;
    this.hasUserInput_ = !!newValue.trim();
    const scrollLeft = input.scrollLeft;
    this.getInputElement().setInput({text: newValue, inline: ''});
    this.getInputElement().setSelectionRange(cursorPos, cursorPos);
    this.scrollOffsetIntoView_(cursorPos, scrollLeft);
    this.updateAimButtonCollapse_();

    if (!this.isInputCleared_(newValue)) {
      // Like `OmniboxViewViews::UpdatePopup()`, only prevent inline
      // autocompletion if the caret isn't at the end of the text, which
      // `queryAutocomplete()` checks.
      this.queryAutocomplete(
          newValue, /*preventInlineAutocomplete=*/ false, /*isOnFocus=*/ false);
    } else {
      this.queryAutocompleteForClearedInput_();
    }
  }

  /**
   * Handles a drop of a URL or text dragged from outside the input, e.g. a
   * link of the page, like `OmniboxViewViews::PerformDrop()`: rather than
   * inserting it where it's dropped, replaces all of the input's text with it
   * (see `getTextToDrop()`) as user input, selects it and focuses the input.
   * Leaves a drop of anything else to Blink, which inserts no text for it.
   */
  private onDropFromOutside_(e: DragEvent) {
    const text = getTextToDrop(e.dataTransfer);
    if (text === null) {
      return;
    }
    e.preventDefault();

    // Like `OmniboxEditModel::SetUserText()`, leave keyword mode.
    this.keywordModeManager.exit();

    // Record the drop as a single edit, which undo reverts to the text and
    // selection from before it.
    const input = this.getInputElement().inputElement;
    this.syncTextfieldModelWithInput_(input.value);
    this.textfieldModel_.selectRange(
        {start: input.selectionStart ?? 0, end: input.selectionEnd ?? 0});
    this.textfieldModel_.replaceAllText(text);
    const selection = {start: 0, end: text.length};
    this.textfieldModel_.selectRange(selection);
    this.lastInputText_ = text;
    this.lastInputSelection_ = selection;
    this.updateEditHistoryState_();

    this.userInputInProgress_ = true;
    this.hasUserInput_ = !!text.trim();
    this.getInputElement().setInput({text, inline: ''});
    this.$.input.focus();
    this.getInputElement().select();
    this.updateAimButtonCollapse_();

    if (!this.isInputCleared_(text)) {
      // The query also sets the text in the browser. So, unlike
      // `OmniboxViewViews::PerformDrop()`, which only starts autocomplete if
      // the omnibox has focus, this also queries if the input wasn't focused.
      // All of the text is selected, which inline autocompletion would
      // replace with a selection of the autocompleted text.
      this.queryAutocomplete(
          text, /*preventInlineAutocomplete=*/ true, /*isOnFocus=*/ false);
    } else {
      this.queryAutocompleteForClearedInput_();
      this.popupPageHandler_.onInputCleared(this.currentSequenceNum_);
    }
  }

  override async onInputWrapperKeydown(e: KeyboardEvent) {
    // Some keys below are handled without calling
    // `super.onInputWrapperKeydown()`, so update the state every key press
    // affects first.
    this.updateStateForKeydown(e);

    this.selectAllOnMouseRelease_ = false;
    this.unelideOnMouseRelease_ = false;
    this.queryZpsOnMouseRelease_ = false;

    const modifier = isMac ? e.metaKey && !e.ctrlKey : e.ctrlKey && !e.metaKey;
    const key = e.key.toLowerCase();

    const isCmdCtrlL = modifier && !e.shiftKey && !e.altKey && key === 'l';
    const isAltD = !isMac && e.altKey && !e.ctrlKey && !e.metaKey &&
        !e.shiftKey && (key === 'd' || e.code === 'KeyD');
    const isFocusLocationShortcut = isCmdCtrlL || isAltD;
    if (isFocusLocationShortcut) {
      // Cmd/Ctrl + L or Alt + D (non-Mac) -> Clear keyword mode if active,
      // select omnibox text, & query ZPS if no user input in progress.
      e.preventDefault();
      e.stopPropagation();
      if (this.keywordModeManager.isInKeywordMode) {
        this.keywordModeManager.clearKeyword(
            this.getInputElement().inputElement.value);
      }
      this.maybeShowFullUrl_();
      this.getInputElement().select();
      if (!this.userInputInProgress_ && !this.dropdownIsVisible) {
        this.queryAutocomplete(
            this.getInputElement().inputElement.value,
            /*preventInlineAutocomplete=*/ false,
            /*isOnFocus=*/ true);
      }
      return;
    }

    if (modifier) {
      if (key === 'z') {
        e.preventDefault();
        e.stopPropagation();
        if (e.shiftKey) {
          // Cmd/Ctrl + Shift + Z -> Redo
          this.redo_();
        } else {
          // Cmd/Ctrl + Z -> Undo
          this.undo_();
        }
        return;
      }
      if (!isMac && key === 'y') {
        // Ctrl + Y -> Redo (Windows / Linux)
        e.preventDefault();
        e.stopPropagation();
        this.redo_();
        return;
      }
      const isFocusSearchShortcut = isMac ?
          (e.altKey && !e.shiftKey && e.code === 'KeyF') :
          (!e.altKey && !e.shiftKey && (key === 'k' || key === 'e'));
      if (isFocusSearchShortcut) {
        // Cmd+Option+F (Mac) or Ctrl+K / Ctrl+E (Win/Linux/CrOS) -> Enter
        // keyword mode for default search engine.
        e.preventDefault();
        e.stopPropagation();
        this.onFocusSearchWithDefaultSearchEngineKeywordMode_();
        return;
      }
    }

    const defaultMatch = this.result?.matches[0];
    // Guard against an empty `fillIntoEdit` clearing the input.
    if (defaultMatch?.fillIntoEdit &&
        this.getInputElement().shouldAcceptAdditionalText(e)) {
      e.preventDefault();
      this.acceptAdditionalText_(defaultMatch.fillIntoEdit);
      return;
    }

    // If the input is already selected, 'ArrowLeft', 'ArrowRight', 'Home',
    // 'End' should collapse the selection. If `Shift` is held, skip this
    // behavior and let Blink handle it.
    if (['ArrowLeft', 'ArrowRight', 'Home', 'End'].includes(e.key) &&
        !e.shiftKey) {
      const input = this.getInputElement().inputElement;
      if (input.selectionStart === 0 &&
          input.selectionEnd === input.value.length) {
        const elidedText = input.value;
        const wasFullUrlShown = this.fullUrlShown_;
        this.showFullUrlOnDeselect_();
        const toStart = e.key === 'ArrowLeft' || e.key === 'Home';
        let caret = toStart ? 0 : input.value.length;
        // Leave keys with modifiers (e.g. Alt+Left to go back) as they were.
        const hasModifier = e.altKey || e.ctrlKey || e.metaKey;
        // Like `OmniboxViewViews`, ArrowLeft puts the caret at the start of
        // the elided URL within the unelided one, e.g. after "https://www.",
        // while Home puts it at the very start.
        if (e.key === 'ArrowLeft' && !hasModifier && !wasFullUrlShown &&
            this.fullUrlShown_) {
          caret = Math.max(0, this.getElidedPrefixLength_(elidedText));
          // Don't let the key's default action move the caret any further,
          // e.g. to before the last "." of "https://www.".
          e.preventDefault();
        }
        input.setSelectionRange(caret, caret);
        // Blink doesn't scroll a text field for `setSelectionRange()`, so
        // scroll the caret into view.
        if (toStart) {
          if (this.multiLineEnabled) {
            input.scrollTop = 0;
          } else {
            input.scrollLeft = 0;
          }
        } else {
          this.getInputElement().scrollToEnd();
        }
      }
    }

    await super.onInputWrapperKeydown(e);
  }

  /**
   * Replaces the input text with `text` (the default match's `fillIntoEdit`
   * when accepting its additional text) as user input, so that the user can
   * edit it.
   */
  private acceptAdditionalText_(text: string) {
    // Record the change as a single edit, which undo reverts to the typed text
    // and caret. The model's selection isn't kept in sync with caret moves
    // (see `onSelectionChanged_()`), so sync it first.
    const input = this.getInputElement().inputElement;
    this.syncTextfieldModelWithInput_(input.value);
    this.textfieldModel_.selectRange(
        {start: input.selectionStart ?? 0, end: input.selectionEnd ?? 0});
    this.textfieldModel_.replaceAllText(text);
    this.lastInputText_ = text;
    this.lastInputSelection_ = this.textfieldModel_.selection;
    this.updateEditHistoryState_();

    this.userInputInProgress_ = true;
    this.hasUserInput_ = !!text.trim();
    // Update the last input and suppress default match autocompletion so
    // Escape-ing and arrowing back to match 0 doesn't reapply the cached
    // default match's stale autocompletion or emphasis onto the new text.
    this.lastQueriedInput = text;
    this.suppressDefaultMatchAutocompletion_ = true;
    this.getInputElement().setInput({text, inline: '', moveCursorToEnd: true});
    this.updateUrlEmphasisFromMatch_();
    this.updateAimButtonCollapse_();
    // Like accepting inline autocompletion (see `onSelectionChanged_()`), this
    // doesn't rerun autocomplete: the matches, and the default match's
    // selection, stay as they are. Notify the browser so it can stop
    // autocomplete and update its text, which it uses e.g. to restore the text
    // on tab switches.
    this.popupPageHandler_.onAcceptAdditionalText(
        text, this.currentSequenceNum_);
  }

  protected onInputPaste_(e: ClipboardEvent) {
    let text = e.clipboardData?.getData('text/plain');
    if (!text && e.clipboardData?.types.includes('text/x-moz-url')) {
      // 'text/x-moz-url' is formatted as "URL\nTitle" when copying bookmarks.
      // Extract the URL part, while dropping the Title part.
      // This logic aligns with the native `GetClipboardText()` behavior in
      // Views.
      text = e.clipboardData.getData('text/x-moz-url').split(/\r?\n/)[0];
    }
    if (!text) {
      return;
    }

    e.preventDefault();
    const sanitizedText = sanitizeTextForPaste(text);
    if (!sanitizedText) {
      return;
    }

    const input = this.getInputElement().inputElement;
    const start = input.selectionStart || 0;
    const end = input.selectionEnd || 0;
    const oldSelection = {start, end};
    const newValue = input.value.substring(0, start) + sanitizedText +
        input.value.substring(end);

    this.syncTextfieldModelWithInput_(input.value);
    this.textfieldModel_.selectRange(oldSelection);
    this.textfieldModel_.paste(sanitizedText);
    this.lastInputText_ = newValue;
    this.lastInputSelection_ = this.textfieldModel_.selection;
    this.updateEditHistoryState_();

    const cursorPos = this.lastInputSelection_.end;

    this.userInputInProgress_ = true;
    this.hasUserInput_ = !!newValue.trim();
    this.getInputElement().setInput({text: newValue, inline: ''});
    this.getInputElement().setSelectionRange(cursorPos, cursorPos);

    // Programmatic selection changes do not automatically scroll the input
    // element. Explicitly adjust scroll position so the trailing caret/pasted
    // text is visible.
    if (this.multiLineEnabled || cursorPos === newValue.length) {
      this.getInputElement().scrollToEnd();
    } else {
      this.scrollOffsetIntoView_(cursorPos, input.scrollLeft);
    }

    const selectionRange = {start: cursorPos, end: cursorPos};
    this.popupPageHandler_.onPaste(
        newValue, selectionRange, this.currentSequenceNum_);

    if (!this.isInputCleared_(newValue)) {
      this.queryAutocomplete(
          newValue, /*preventInlineAutocomplete=*/ true, /*isOnFocus=*/ false);
    } else {
      this.queryAutocompleteForClearedInput_();
    }
  }

  private onInputCutOrCopy_(e: ClipboardEvent, isCut: boolean) {
    const input = this.getInputElement().inputElement;
    const start = input.selectionStart || 0;
    const end = input.selectionEnd || 0;
    if (start === end) {
      return;
    }

    e.preventDefault();
    const oldValue = input.value;
    this.popupPageHandler_.onCutOrCopy(
        this.currentSequenceNum_, isCut, oldValue, {start, end});

    if (isCut) {
      this.syncTextfieldModelWithInput_(oldValue);
      this.textfieldModel_.selectRange({start, end});
      this.textfieldModel_.cut();
      this.lastInputText_ = this.textfieldModel_.text;
      this.lastInputSelection_ = this.textfieldModel_.selection;
      this.updateEditHistoryState_();

      const newValue = this.textfieldModel_.text;
      const cursorPos = this.lastInputSelection_.end;

      this.userInputInProgress_ = true;
      this.hasUserInput_ = !!newValue.trim();
      this.getInputElement().setInput({text: newValue, inline: ''});
      this.getInputElement().setSelectionRange(cursorPos, cursorPos);

      if (!this.isInputCleared_(newValue)) {
        this.queryAutocomplete(
            newValue, /*preventInlineAutocomplete=*/ true,
            /*isOnFocus=*/ false);
      } else {
        this.queryAutocompleteForClearedInput_();
      }
    }
  }

  /**
   * Adopts `text`, the text `#input` shows, as the text of `textfieldModel_` if
   * the model holds different text, so that an edit applied to the model (e.g.
   * a cut or paste) acts on the text the user sees. `#input` can show text that
   * was never recorded in the model, e.g. a match previewed via arrow-key
   * navigation or inline autocompletion. The switch is recorded as an edit of
   * its own, so undo first reverts the cut or paste, then goes back to the
   * model's previous text (e.g. what the user typed), then through the earlier
   * edits.
   */
  private syncTextfieldModelWithInput_(text: string) {
    if (this.textfieldModel_.text === text) {
      return;
    }
    this.textfieldModel_.replaceAllText(text);
  }

  protected onInputCopy_(e: ClipboardEvent) {
    this.onInputCutOrCopy_(e, /*isCut=*/ false);
  }

  protected onInputCut_(e: ClipboardEvent) {
    this.onInputCutOrCopy_(e, /*isCut=*/ true);
  }

  private showFullUrlOnDeselect_() {
    if (this.userInputInProgress_) {
      return;
    }
    const input = this.getInputElement().inputElement;
    if (input.selectionEnd === null || input.selectionStart === null) {
      return;
    }
    if (input.selectionEnd - input.selectionStart === input.value.length) {
      this.maybeShowFullUrl_();
    }
  }

  /**
   * Returns whether the input shows an elided URL, i.e. one that
   * `maybeShowFullUrl_()` would replace with `fullUrl_`, and all of it is
   * selected.
   */
  private isElidedUrlAllSelected_(): boolean {
    const input = this.getInputElement().inputElement;
    return !this.fullUrlShown_ && !this.userInputInProgress_ &&
        !!this.fullUrl_ && !!input.value && input.value !== this.fullUrl_ &&
        input.selectionStart === 0 && input.selectionEnd === input.value.length;
  }

  /**
   * Returns whether the input shows the unedited permanent text, either elided
   * (`permanentDisplayText_`) or not (`fullUrl_`), and all of it is selected.
   * Like `OmniboxEditModel::AdjustTextForCopy()`, this compares the text, since
   * an unedited input can also show other text, e.g. of a selected match.
   */
  private isPermanentTextAllSelected_(): boolean {
    const input = this.getInputElement().inputElement;
    return !this.userInputInProgress_ && !!input.value &&
        (input.value === this.permanentDisplayText_ ||
         input.value === this.fullUrl_) &&
        input.selectionStart === 0 && input.selectionEnd === input.value.length;
  }

  /**
   * Unelides the URL, keeping the caret (or selection) on the same characters
   * by shifting it past the prefix (e.g. "https://www.") that was elided. Does
   * nothing if all the text is selected. Compare
   * `OmniboxViewViews::UnapplySteadyStateElisions()` for mouse release.
   */
  private unelideAndUpdateSelection_() {
    const input = this.getInputElement().inputElement;
    const elidedText = input.value;
    let start = input.selectionStart ?? 0;
    let end = input.selectionEnd ?? 0;
    const direction = input.selectionDirection ?? undefined;
    // If everything is selected, the user likely does not intend to edit the
    // URL.
    if (this.fullUrlShown_ || (start === 0 && end === elidedText.length)) {
      return;
    }
    const scrollLeft = input.scrollLeft;
    this.maybeShowFullUrl_();
    if (!this.fullUrlShown_) {
      return;
    }

    // Find the length of the prefix that was chopped off to form the elided
    // URL.
    const offset = this.getElidedPrefixLength_(elidedText);
    if (offset === -1) {
      return;
    }

    // Keep the selection on the same characters. Unlike Views, a selection
    // that starts at the beginning of the elided URL is not extended over the
    // elided prefix, for simplicity.
    start += offset;
    end += offset;
    this.getInputElement().setSelectionRange(start, end, direction);
    this.lastInputSelection_ = {start, end};
    // Uneliding shifts the caret by the elided prefix, e.g. past the end of the
    // visible text after a click at its end. Like Views, keep the scroll
    // offset, but scroll as little as needed to show the caret.
    this.scrollOffsetIntoView_(
        direction === 'backward' ? start : end, scrollLeft);
  }

  /**
   * Returns the length of the prefix (e.g. "https://www.") that was chopped
   * off `fullUrl_` to form `elidedText`, or -1 if `elidedText` isn't an elided
   * form of `fullUrl_`.
   */
  private getElidedPrefixLength_(elidedText: string): number {
    // This only works because only prefixes are elided from the full URL.
    let offset = this.fullUrl_.indexOf(elidedText);
    // Some intranet URLs have an elided form that's not a substring of the full
    // URL, e.g. "https://foobar" has the elided form "foobar/". In this case,
    // chop off the trailing slash and search again.
    if (offset === -1 && elidedText.endsWith('/')) {
      offset = this.fullUrl_.indexOf(elidedText.slice(0, -1));
    }
    return offset;
  }

  private isChromeScheme_(): boolean {
    try {
      const url = new URL(this.fullUrl_);
      return url.protocol === 'chrome:' || url.protocol === 'chrome-untrusted:';
    } catch (e) {
      // Invalid URL string
      return false;
    }
  }

  /**
   * Returns the unedited webpage URL to display its favicon in the searchbox
   * icon when the user is focused on a page before typing. Returns an empty
   * string while user input is in progress (to show the default search provider
   * icon, e.g. Super G, instead of the webpage favicon) or when on the NTP.
   */
  protected computeCurrentPageUrl_(): string {
    if (this.userInputInProgress_) {
      return '';
    }
    const pageUrl = this.fullUrl_ || this.permanentDisplayText_;
    return isNtpUrl(pageUrl) ? '' : pageUrl;
  }

  /**
   * Returns the match to use for the searchbox input element.
   * While user input is in progress, preserves `lastSelectedMatch_` when
   * results are cleared on blur or tab switch so the icon does not fall back
   * to the default icon.
   */
  protected computeSelectedMatchForInput_(): AutocompleteMatch|null {
    if (this.selectedMatch) {
      return this.selectedMatch;
    }
    if (!this.result && this.userInputInProgress_) {
      return this.lastSelectedMatch_;
    }
    return null;
  }

  /**
   * Reports selection changes back to C++.
   */
  private onSelectionChanged_() {
    const input = this.$.input.inputElement;
    this.hasInputSelection_ = input.selectionStart !== input.selectionEnd;
    // Suppress selection updates during active IME text composition.
    if (this.shadowRoot.activeElement !== this.$.input || this.isComposing_) {
      return;
    }

    const start = input.selectionStart || 0;
    const end = input.selectionEnd || 0;

    // When inline autocomplete is active and the user moves the caret or
    // changes selection away from the default inline selection range, accept
    // the inline autocomplete as user input and commit the current edit.
    const lastInput = this.getInputElement().lastInput();
    if (lastInput.inline && !this.isUndoRedo_) {
      const fullText = lastInput.text + lastInput.inline;
      const isInlineSelection =
          start === lastInput.text.length && end === fullText.length;
      if (!isInlineSelection) {
        this.getInputElement().setInput({
          text: fullText,
          inline: '',
          // Accepting the inline autocompletion doesn't change the default
          // match, so keep showing its additional text. A second ArrowRight
          // then accepts the URL it shows.
          additionalText: this.getInputElement().additionalText(),
        });
        this.getInputElement().setSelectionRange(start, end);
        this.lastInputText_ = fullText;
      }
      this.textfieldModel_.commitCurrentEdit();
    }

    this.lastInputSelection_ = {start, end};
    this.popupPageHandler_.onSelectionChanged(
        {start, end}, this.currentSequenceNum_, this.fullUrlShown_);
  }

  /**
   * Sets the input text and applies selection range synchronously regardless of
   * focus.
   */
  private onSetInputState_(state: OmniboxInputState) {
    markOnce('OmniboxPopupSearchboxElement::onSetInputState_');
    if (state.isTabSwitch) {
      performance.mark(
          'OmniboxPopupSearchboxElement::onSetInputState_:TabSwitch');
    }

    // Like `OmniboxViewViews::SaveStateToTab()`, end any IME composition
    // before showing another tab's text, so that the IME doesn't keep composing
    // into it. This compares tab IDs since `isTabSwitch` is false for a new tab
    // that focuses the omnibox. There's no web API to end a composition, but
    // blurring the input does it: Blink commits the composition, whose text is
    // already in the old tab's draft, and the browser cancels the IME's
    // composition. The input is refocused below if the new tab's omnibox is
    // focused.
    if (this.isComposing_ && state.tabId !== this.tabId_) {
      this.$.input.blur();
      // The old tab's draft has the composed text, but the caret from before
      // it. A query for `getTabId()`, i.e. the old tab, just updates that tab's
      // draft, unless `ClearPopup` made `tabId_` stale.
      if (this.hasReceivedInitialInputState_ &&
          !this.isInputCleared_(this.lastInputText_)) {
        this.queryAutocomplete(
            this.lastInputText_, /*preventInlineAutocomplete=*/ false,
            /*isOnFocus=*/ false);
      }
    }
    this.hasReceivedInitialInputState_ = true;

    let text = state.text;
    let selection = state.selection;

    // Handle race condition where user typed characters into WebUI while
    // the SetInputState IPC was in-flight from native Views.
    if (this.hasDirectUserDomInput_ && state.userInputInProgress &&
        !state.isTabSwitch) {
      const lastInput = this.getInputElement().lastInput();
      const userTypedVal = this.lastInputText_ || lastInput.text ||
          this.getInputElement().getInputValue();
      if (userTypedVal) {
        if (!userTypedVal.startsWith(state.text)) {
          text = state.text + userTypedVal;
          selection = {start: text.length, end: text.length};
        } else if (userTypedVal.length > state.text.length) {
          text = userTypedVal;
          selection = {start: text.length, end: text.length};
        }
      }
    }
    this.hasDirectUserDomInput_ = false;

    this.fullUrlShown_ = false;
    this.$.input.setInputText(text);
    this.userInputInProgress_ = state.userInputInProgress;
    this.urlEmphasis_ = state.urlEmphasis;
    this.unelidedUrlEmphasis_ = state.unelidedUrlEmphasis;
    this.$.input.urlEmphasis = text === state.text ? state.urlEmphasis : null;
    this.hasUserInput_ = state.userInputInProgress && !!text.trim();
    this.currentSequenceNum_ = state.sequenceNumber;
    if (state.tabId !== this.tabId_) {
      // Like in Views, another tab's omnibox is another focus session.
      // `updated()` requests the hint for it.
      this.resetAimHint_();
      this.requestUpdate();
    }
    this.tabId_ = state.tabId;
    this.fullUrl_ = state.fullUrl;
    this.permanentDisplayText_ = state.permanentDisplayText;
    this.dragUrl_ = state.dragUrl;
    this.textInputType_ = state.prefersUrlInput ? 'url' : 'search';
    this.isComposing_ = false;
    const keywordChanged =
        this.inputKeywordModel?.keyword !== state.keywordModel?.keyword ||
        this.inputKeywordModel?.type !== state.keywordModel?.type;
    this.keywordModeManager.inputKeywordModel = state.keywordModel;
    this.lastInputText_ = text;
    this.lastInputSelection_ = selection;
    // Clear edit history and set baseline text on hard state resets (e.g. tab
    // switch, revert), but preserve active edit history if an IPC arrives
    // while the user is actively typing in the same tab.
    if (state.isTabSwitch || !state.userInputInProgress) {
      this.textfieldModel_.setInitialText(text, selection);
      this.lastSelectedMatch_ =
          (state.userInputInProgress && state.currentMatch) ?
          state.currentMatch :
          null;
    }
    this.updateEditHistoryState_();

    // Prevent stale matches from a different context from lingering.
    if (state.isTabSwitch || !state.isFocused || keywordChanged ||
        (!state.userInputInProgress &&
         state.matchesUpdate === MatchesUpdate.kDefault)) {
      this.clearAutocompleteMatches();
    } else if (state.matchesUpdate === MatchesUpdate.kPreserveMatches) {
      // Keep the visible matches (e.g. for the second click of a double-click
      // whose first click opened the dropdown), but stop any in-flight query so
      // that it does not replace them after the selection changed.
      this.pageHandler().stopAutocomplete(/*clearResult=*/ false);
    }

    const wasLogicallyFocused = this.isLogicallyFocused_;
    this.isLogicallyFocused_ = state.isFocused;

    if (state.isFocused) {
      if (document.visibilityState === 'visible') {
        this.deferredFocusAction_ = null;
        this.$.input.focus();
      } else {
        this.deferredFocusAction_ = DeferredFocusAction.FOCUS;
      }
    } else {
      this.deferredFocusAction_ = null;
      this.$.input.blur();
      this.resetAimHint_();
    }
    if (state.showFullUrl) {
      this.maybeShowFullUrl_();
    }

    this.hasInputSelection_ = selection.start !== selection.end;

    // Key on the logical focus state rather than DOM focus, since focusing may
    // be deferred (see above) while the document is hidden.
    this.selectRange(selection, state.isFocused);
    this.getDropdownElement().unselect();

    // Records user timing marks for tab state restoration and browser/tab
    // focus readiness.
    // TODO(crbug.com/553005514): - Add `afterNextPaint` for more accurate tab
    // switch timing, if necessary.
    if (state.isTabSwitch && state.isFocused) {
      performance.mark(
          'OmniboxPopupSearchboxElement::onSetInputState_:TabSwitchCaretReady');
    } else if (
        state.isFocused && document.visibilityState === 'visible' &&
        !this.hasInputSelection_) {
      // Records user timing marks when the input field is focused and the caret
      // is positioned in the DOM without text selection, indicating readiness
      // for user input. The first invocation marks the startup of the browser,
      // while the subsequent focus event marks the first, warm new tab focus.
      // Placed before `queryAutocomplete()` to isolate input hydration from ZPS
      // query dispatch.
      if (!markOnce(
              'OmniboxPopupSearchboxElement::onSetInputState_:StartupCaretReady')) {
        markOnce(
            'OmniboxPopupSearchboxElement::onSetInputState_:NewTabCaretReady');
      }
    }

    // If zero-prefix suggestions are requested by the new state, initiate
    // an on-focus autocomplete query.
    if (state.matchesUpdate === MatchesUpdate.kQueryZps) {
      this.queryAutocomplete(
          text, /*preventInlineAutocomplete=*/ false,
          /*isOnFocus=*/ true);
    } else if (text !== state.text) {
      this.queryAutocomplete(
          text, /*preventInlineAutocomplete=*/ false,
          /*isOnFocus=*/ false);
      this.popupPageHandler_.onSelectionChanged(
          selection, this.currentSequenceNum_, this.fullUrlShown_);
    } else {
      // Prevent stale tracking of queried input across state updates.
      this.lastQueriedInput = text;
    }

    // Focusing the omnibox with a zero-prefix query keeps the dropdown closed
    // until the results arrive. Unless the collapsed focus ring was already
    // showing, hide it meanwhile, so that it doesn't flash before the dropdown
    // opens.
    this.setZpsPending_(
        state.matchesUpdate === MatchesUpdate.kQueryZps && state.isFocused &&
        !this.dropdownIsVisible && (this.zpsPending_ || !wasLogicallyFocused));

    // Record the latency journey, which ends when the frame showing the new
    // text, selection and focus is presented once the document is visible and
    // has focus (see `LatencyJourneyRecorder`). Done last, still in this task,
    // so that it can't affect the state handling.
    this.latencyJourneyRecorder_.onInputStateApplied(state);
  }

  override updateInputForSelection(
      nextSelection: OmniboxPopupSelection, key: string) {
    super.updateInputForSelection(nextSelection, key);
    if (this.selectedMatch || nextSelection.line === -1) {
      this.fullUrlShown_ = false;
    }
    this.updateUrlEmphasisFromMatch_();
  }

  private getSteadyStateUrlEmphasis_(): UrlEmphasis|null {
    return this.fullUrlShown_ ?
        (this.unelidedUrlEmphasis_ ?? this.urlEmphasis_) :
        this.urlEmphasis_;
  }

  private updateUrlEmphasisFromMatch_() {
    const match = this.result?.matches?.[this.matchIndex] ?? null;
    if (match &&
        !(this.matchIndex === 0 && this.suppressDefaultMatchAutocompletion_)) {
      this.$.input.urlEmphasis = match.urlEmphasis;
    } else if (!this.userInputInProgress_) {
      this.$.input.urlEmphasis = this.getSteadyStateUrlEmphasis_();
    } else {
      this.$.input.urlEmphasis = null;
    }
  }

  /**
   * Called by C++ via `SetFocus` Mojo IPC when the browser refocuses the
   * Omnibox while the popup is already open (or during tab restoration). If the
   * document is visible, focuses the input element while preserving the
   * active selection range. If hidden, defers the focus action until
   * `visibilitychange`.
   */
  private onSetFocus_(
      isFocused: boolean, queryZps: boolean = false, selectAll: boolean = false,
      showFullUrl: boolean = false) {
    const wasLogicallyFocused = this.isLogicallyFocused_;
    this.isLogicallyFocused_ = isFocused;
    if (isFocused) {
      if (showFullUrl) {
        // Focus Location requests exit keyword mode if the input already has
        // focus.
        if (this.shadowRoot?.activeElement === this.$.input) {
          this.keywordModeManager.clearKeyword(
              this.getInputElement().inputElement.value);
        }
        this.maybeShowFullUrl_();
      }
      if (document.visibilityState === 'visible') {
        this.deferredFocusAction_ = null;
        this.$.input.focus();
        if (selectAll) {
          this.getInputElement().select();
        }
      } else {
        // Defer focusing (and selecting text if selectAll is true) if the
        // document is currently hidden, as DOM focus calls on hidden documents
        // may be ignored.
        this.deferredFocusAction_ = selectAll ?
            DeferredFocusAction.FOCUS_AND_SELECT :
            DeferredFocusAction.FOCUS;
      }
      if (queryZps && !this.userInputInProgress_ && !this.dropdownIsVisible) {
        this.queryAutocomplete(
            this.getInputElement().inputElement.value,
            /*preventInlineAutocomplete=*/ false,
            /*isOnFocus=*/ true);
        // The dropdown stays closed until the results of this zero-prefix
        // query arrive. Unless the collapsed focus ring was already showing,
        // hide it meanwhile, so that it doesn't flash before the dropdown
        // opens.
        if (!wasLogicallyFocused) {
          this.setZpsPending_(true);
        }
      }
    } else {
      this.deferredFocusAction_ = null;
      this.handleFocusLost_();
      // The input no longer shows the focus that a latency journey ends on,
      // whether the journey still waits for the document or for its frame.
      this.latencyJourneyRecorder_.onInputStateReplaced();
    }
  }

  /**
   * Enters keyword mode for the default search engine, clearing permanent URL
   * text (or selecting all existing user draft text) and querying autocomplete.
   */
  private onFocusSearchWithDefaultSearchEngineKeywordMode_() {
    if (!this.keywordModeManager.enterDefaultSearchEngineKeywordMode(
            KeywordModeEntryMethod.KEYBOARD_SHORTCUT)) {
      return;
    }
    // The input no longer shows the state that a latency journey ends on,
    // whether the journey still waits for the document or for its frame.
    this.latencyJourneyRecorder_.onInputStateReplaced();

    if (!this.userInputInProgress_) {
      // Clear permanent URL text and transition to user input mode with empty
      // text.
      this.fullUrlShown_ = false;
      this.$.input.setInputText('');
      this.userInputInProgress_ = true;
      this.hasUserInput_ = false;
      this.lastInputText_ = '';
      this.lastInputSelection_ = {start: 0, end: 0};
      this.textfieldModel_.setInitialText('', {start: 0, end: 0});
      this.updateEditHistoryState_();
    } else {
      // Preserve existing user draft text and select all of it.
      this.getInputElement().select();
    }

    this.queryAutocomplete(
        this.getInputElement().inputElement.value,
        /*preventInlineAutocomplete=*/ false,
        /*isOnFocus=*/ false);
  }

  /**
   * Called by C++ via `ClearPopup` Mojo IPC when the popup is being hidden.
   * Clears input text, selection range, and matches before resolving the Mojo
   * callback to complete the hide handshake.
   */
  private async onClearPopup_(): Promise<void> {
    this.latencyJourneyRecorder_.onInputStateReplaced();
    this.hasReceivedInitialInputState_ = false;
    this.hasDirectUserDomInput_ = false;
    this.lastSelectedMatch_ = null;
    this.$.input.setInputText('');
    this.getInputElement().blur();
    // Hiding the popup leaves DOM focus on the AIM button without firing
    // `focusout`, so reset its focus state, or a reshown popup would show the
    // placeholder.
    this.aimButtonFocused_ = false;
    this.resetAimHint_();
    // The popup may be hidden while the omnibox is still logically focused
    // (e.g. after opening a match), without a `SetFocus(false)`. Reset that
    // too, so that the next show doesn't paint the collapsed focus ring before
    // its `SetInputState`, nor treat its focus as already shown.
    this.isLogicallyFocused_ = false;
    this.clearAutocompleteMatches();
    await this.updateComplete;
  }
  /**
   * Resets selection range, blurs input, clears autocomplete matches, and
   * resets AIM button visibility when focus is lost to external targets or when
   * clicking outside.
   */
  private handleFocusLost_() {
    this.hasDirectUserDomInput_ = false;
    this.selectAllOnMouseRelease_ = false;
    this.queryZpsOnMouseRelease_ = false;
    this.clickQueriedZps_ = false;
    // Ctrl may be released while the omnibox doesn't have focus, so forget
    // it was pressed.
    this.controlKeyState = ControlKeyState.UP;
    const lastInput = this.getInputElement().lastInput();
    if (lastInput.inline) {
      const fullText = lastInput.text + lastInput.inline;
      this.getInputElement().setInput({text: fullText, inline: ''});
      this.lastInputText_ = fullText;
      this.textfieldModel_.commitCurrentEdit();
    }
    this.getInputElement().setSelectionRange(0, 0);
    this.lastInputSelection_ = {start: 0, end: 0};
    this.getInputElement().blur();
    // Show the start of the text, so that the #mirror elides its end. Blink
    // scrolls an <input> back to its start on blur, but only fires blur (from
    // `blur()`) while the page has system focus, so don't rely on it.
    this.getInputElement().inputElement.scrollLeft = 0;
    // Cache the selected match before clearing autocomplete results so the
    // searchbox icon does not fall back to the default icon while blurred.
    if (this.selectedMatch) {
      this.lastSelectedMatch_ = this.selectedMatch;
    }
    // Clear autocomplete results so clicking into omnibox_view_views
    // registers that the popup is closed. This enables
    // select_all_on_mouse_release_ (in omnibox_view_views) to be set to the
    // correct value.
    this.clearAutocompleteMatches();
    // Due to inconsistent focus detection, resetting AIM button visibility
    // here is necessary in order to guarantee that the AIM button is hidden
    // when the user defocuses the Omnibox.
    this.aimButtonVisible_ = false;
    this.resetAimHint_();
  }

  /**
   * Applies `selection` to `#input`. If a partial sub-range is requested while
   * displaying an elided URL, unelides `fullUrl_` first before selecting.
   * `isFocused` is whether the input is (or is about to be, if focusing is
   * deferred) focused. An unfocused input shows the start of its text, which
   * the #mirror then elides at its end.
   */
  private selectRange(
      selection: {start: number, end: number}, isFocused: boolean) {
    const {start, end} = selection;
    const input = this.getInputElement().inputElement.value;
    const isFullSelection =
        Math.abs(start - end) === input.length && input.length > 0;

    // If a partial sub-range (e.g. from double click or drag) is requested
    // while displaying an elided URL, unelide to `fullUrl_` before applying
    // the selection so the highlight matches full URL coordinates exactly.
    if (start !== end && !isFullSelection) {
      this.maybeShowFullUrl_();
    }

    const isLogicallyFocused = this.shadowRoot?.activeElement === this.$.input;
    if (isFullSelection && isLogicallyFocused) {
      this.getInputElement().select();
      // `select()` doesn't scroll either, so the input would keep its old
      // offset. Show the start, as the native omnibox does after a select-all.
      this.getInputElement().inputElement.scrollLeft = 0;
    } else {
      // `selection` mirrors a native `gfx::Range`, whose `end` is the caret, so
      // a right-to-left native selection arrives with `start > end`. Keep it
      // backward so the caret stays on the end the user was dragging.
      const selStart = Math.min(start, end);
      const selEnd = Math.max(start, end);
      this.$.input.setSelectionRange(
          selStart, selEnd, start > end ? 'backward' : 'none');
      const inputEl = this.getInputElement().inputElement;
      // Blink only scrolls an unfocused input back to its start when it blurs,
      // so e.g. a draft restored unfocused (on a tab switch) with the caret at
      // its end would otherwise stay scrolled, with the ellipsis out of view.
      if (!isFocused || (selStart === 0 && selEnd === 0)) {
        inputEl.scrollLeft = 0;
      } else if (
          selStart === inputEl.value.length &&
          selEnd === inputEl.value.length) {
        this.getInputElement().scrollToEnd();
      } else if (!isFullSelection) {
        this.scrollSelectionStartIntoView_(selStart);
        // Then scroll only as far past the start as the caret (`end`) needs. A
        // range handed off from the native omnibox is usually a drag, which
        // scrolled its text to keep the caret in view (see
        // OmniboxViewViews::OnMousePressed()), so this shows about the same
        // part of the text, give or take the two inputs' widths.
        this.scrollOffsetIntoView_(end, inputEl.scrollLeft);
      }
    }
  }

  /**
   * Scrolls the single-line input to the start of the text, or only as far past
   * it as needed to show the selection start at `selStart`. The native omnibox
   * shows the elided URL from its start while unfocused, so a range handed off
   * from it starts where the user saw it. Blink doesn't scroll a text field for
   * `setSelectionRange()`, so without this the input keeps its old scroll
   * offset.
   */
  private scrollSelectionStartIntoView_(selStart: number) {
    this.scrollOffsetIntoView_(selStart, /*fromScrollLeft=*/ 0);
  }

  /**
   * Scrolls the single-line input as little as needed from `fromScrollLeft` to
   * show the caret at `offset`, like `gfx::RenderText` does in Views. Blink
   * doesn't scroll a text field for `setSelectionRange()`.
   */
  private scrollOffsetIntoView_(offset: number, fromScrollLeft: number) {
    if (this.multiLineEnabled) {
      return;
    }
    const inputEl = this.getInputElement().inputElement;
    const visibleWidth = this.getVisibleTextWidth_(inputEl);
    if (visibleWidth <= 0) {
      return;
    }
    const isRtl = window.getComputedStyle(inputEl).direction === 'rtl';
    // The width of the text before `offset` is only the caret's distance from
    // the start edge if all of the text is laid out in one direction. RTL text
    // lays out runs like an English word or a number LTR, so leave its scroll
    // offset as is.
    if (isRtl && LTR_RUN_CHARACTER.test(inputEl.value)) {
      return;
    }
    const offsetFromStart =
        this.getTextWidth_(inputEl.value.substring(0, offset), inputEl);
    const fromScrolled = isRtl ? -fromScrollLeft : fromScrollLeft;
    // Leave room for the 1px caret at `offset`.
    const scrolled = Math.min(
        offsetFromStart,
        Math.max(0, fromScrolled, offsetFromStart + 1 - visibleWidth));
    inputEl.scrollLeft = isRtl ? -scrolled : scrolled;
  }

  /**
   * Returns the width of the single-line input's text area (its content box).
   * Doesn't use `clientWidth`: for text fields, it already excludes the inline
   * padding while the InputClientRectWithoutInlinePadding Blink feature is
   * enabled (the default), but includes it otherwise.
   */
  private getVisibleTextWidth_(inputEl: HTMLElement): number {
    const style = window.getComputedStyle(inputEl);
    return inputEl.offsetWidth - parseFloat(style.paddingLeft) -
        parseFloat(style.paddingRight) - parseFloat(style.borderLeftWidth) -
        parseFloat(style.borderRightWidth);
  }

  private maybeShowFullUrl_() {
    if (this.fullUrlShown_ || this.userInputInProgress_ || !this.fullUrl_) {
      return;
    }
    this.fullUrlShown_ = true;
    this.$.input.setInputText(this.fullUrl_);
    this.$.input.urlEmphasis = this.unelidedUrlEmphasis_ ?? this.urlEmphasis_;
    this.lastInputText_ = this.fullUrl_;
    const len = this.fullUrl_.length;
    this.lastInputSelection_ = {start: len, end: len};
    this.textfieldModel_.setInitialText(this.fullUrl_, {start: len, end: len});
    this.updateEditHistoryState_();
    this.updateAimButtonCollapse_();
  }

  protected onInputFocusin_() {
    this.searchboxPageHandler_.onFocusChanged(true);
    this.maybeRequestAimHint_();
  }

  protected onComposeButtonFocusin_() {
    this.aimButtonFocused_ = true;
  }

  protected onComposeButtonFocusout_() {
    this.aimButtonFocused_ = false;
  }

  protected computeInputPlaceholderText_(): string {
    if (this.aimButtonFocused_) {
      return this.dsePlaceholderText_;
    }
    return this.shouldShowAimHint_() ? this.aimHintText_ : '';
  }

  protected shouldShowAimHint_(): boolean {
    return !!this.aimHintText_ && this.canShowAimHint_();
  }

  // Like in Views, the hint needs a visible AIM button and no focused button.
  // A keyword's placeholder takes precedence.
  private canShowAimHint_(): boolean {
    return this.aimButtonVisible_ && !this.aimButtonFocused_ &&
        this.selection.state === SelectionLineState.kNormal &&
        !this.inKeywordMode;
  }

  // Asks the browser for the AIM hint once the focused, empty input can show
  // it. Asking counts as an impression, so ask only once per focus session.
  private maybeRequestAimHint_() {
    // Unlike for `isInputEmpty()`, whitespace counts as text: it hides the
    // placeholder.
    if (this.aimHintRequest_ || !this.canShowAimHint_() ||
        this.shadowRoot?.activeElement !== this.$.input ||
        this.$.input.getInputValue()) {
      return;
    }
    const request = this.popupPageHandler_.requestAimHint();
    this.aimHintRequest_ = request;
    request.then(({hint}) => {
      // Ignore the reply if the focus session ended in the meantime.
      if (this.aimHintRequest_ === request) {
        this.aimHintText_ = hint;
      }
    });
  }

  // Ends the hint's focus session, so that the next one asks the browser again.
  private resetAimHint_() {
    this.aimHintRequest_ = null;
    this.aimHintText_ = '';
  }

  private computeDsePlaceholderText_(
      placeholderType: PlaceholderType, searchEngineName: string): string {
    switch (placeholderType) {
      case PlaceholderType.kSearchOrTypeUrl:
        return this.i18n('omniboxSearchOrTypeUrlPlaceholder', searchEngineName);
      case PlaceholderType.kAskOrTypeUrl:
        return this.i18n('omniboxAskOrTypeUrlPlaceholder', searchEngineName);
      case PlaceholderType.kNone:
        return '';
      default:
        assertNotReachedCase(placeholderType);
    }
  }

  /**
   * Re-applies the unbounded window state and executes deferred focus (`FOCUS`
   * / `FOCUS_AND_SELECT`) once the tab transitions from hidden to visible
   * (`document.visibilityState === 'visible'`), then lets
   * `latencyJourneyRecorder_` report a latency journey that waited for it.
   * Also tells `latencyJourneyRecorder_` when the tab is hidden.
   */
  private onVisibilityChange_() {
    if (document.visibilityState !== 'visible') {
      this.latencyJourneyRecorder_.onDocumentHidden();
      return;
    }
    // Re-apply the dropdown state that was skipped while hidden.
    this.updateUnboundedWindow_();
    if (this.deferredFocusAction_ !== null) {
      const action = this.deferredFocusAction_;
      this.deferredFocusAction_ = null;
      this.$.input.focus();
      if (action === DeferredFocusAction.FOCUS_AND_SELECT) {
        this.getInputElement().select();
      }
    }
    this.latencyJourneyRecorder_.onDocumentVisible();
  }

  // Pops #inputWrapper out of the WebView while the dropdown is visible.
  private updateUnboundedWindow_() {
    if (!this.unboundedSupported_) {
      return;
    }
    const wrapper = this.$.inputWrapper as UnboundedElement;
    if (this.dropdownIsVisible === wrapper.matches(':unbounded')) {
      return;
    }
    // showUnboundedElement() rejects while the document is hidden (its
    // lifecycle is throttled). Don't call it; visibilitychange re-applies.
    if (this.dropdownIsVisible && document.visibilityState !== 'visible') {
      return;
    }
    (this.dropdownIsVisible ? wrapper.showUnboundedElement() :
                              wrapper.hideUnboundedElement())
        .catch(err => {
          // AbortError: the dropdown toggled again before this finished.
          if (!(err instanceof DOMException && err.name === 'AbortError')) {
            console.warn(err);
          }
        });
  }

  // Copied from `WebuiBrowserSearchboxElement` in
  // chrome/browser/resources/webui_browser/webui_browser_searchbox.ts.
  protected onInputWrapperBeforetoggle_(e: ToggleEvent) {
    if (e.newState !== 'closed') {
      return;
    }
    if (!e.cancelable) {
      // The window closes regardless: `hideUnboundedElement()`, called once
      // the dropdown is already hidden, or the platform (e.g. on window
      // deactivation). `#inputWrapper` goes back into the WebView, which would
      // clip the dropdown, so clear matches and hide it if still open.
      if (this.dropdownIsVisible) {
        this.clearAutocompleteMatches();
      }
      return;
    }
    // An interactive dismissal (e.g. a pointer press outside of the window).
    // The searchbox owns the dropdown's visibility, so cancel it: an outside
    // press still reaches the page and closes the dropdown through focusout if
    // focus leaves the searchbox. Escape doesn't request a dismissal while the
    // searchbox handles it: `handleKeyNavigation()` consumes the keydown.
    e.preventDefault();
  }

  /**
   * Updates `textfieldModel_` with text modifications (insertion, deletion,
   * replacement) for undo/redo history tracking.
   */
  private updateTextfieldModel_(newValue: string, isComposing: boolean) {
    if (isComposing || this.isUndoRedo_) {
      return;
    }

    const lastInput = this.getInputElement().lastInput();
    const hasInline = !!lastInput.inline;
    const oldText = this.lastInputText_;
    const oldSelection = hasInline ?
        {start: oldText.length, end: oldText.length} :
        this.lastInputSelection_;

    const start = oldSelection.start;
    const end = oldSelection.end;
    const oldLen = oldText.length;
    const newLen = newValue.length;

    this.textfieldModel_.selectRange(oldSelection);

    if (start !== end) {
      // User selected a non-empty span of text...
      const insertedLength = newLen - (oldLen - (end - start));
      const insertedText = insertedLength > 0 ?
          newValue.substring(start, start + insertedLength) :
          '';

      if (insertedText) {
        // ...then replaced it with a new non-empty string.
        const mergeable = insertedText.length === 1;
        this.textfieldModel_.insertText(insertedText, mergeable);
        if (hasInline) {
          this.textfieldModel_.commitCurrentEdit();
        }
      } else {
        // ...then deleted the selected text.
        this.textfieldModel_.backspace();
      }
    } else {
      // User had an empty selection range (i.e. only the caret was present at
      // a specific index)...
      if (newLen > oldLen) {
        // ...then inserted some text.
        const insertedLength = newLen - oldLen;
        const insertedText = newValue.substring(start, start + insertedLength);
        if (insertedText) {
          const mergeable = insertedText.length === 1;
          this.textfieldModel_.insertText(insertedText, mergeable);
          if (hasInline) {
            this.textfieldModel_.commitCurrentEdit();
          }
        }
      } else if (newLen < oldLen) {
        // ...then deleted some text.
        const inputEl = this.getInputElement().inputElement;
        const currentCursorPos = inputEl.selectionStart || 0;
        const isBackward = currentCursorPos < start;
        if (isBackward) {
          const delStart = currentCursorPos;
          const delEnd = start;
          if (delEnd - delStart > 1) {
            // Word or multi-character backspace (e.g. Alt/Ctrl + Backspace).
            this.textfieldModel_.selectRange({start: delStart, end: delEnd});
          }
          this.textfieldModel_.backspace();
        } else {
          const delStart = start;
          const delEnd = start + (oldLen - newLen);
          if (delEnd - delStart > 1) {
            // Word or multi-character delete (e.g. Alt/Ctrl + Delete).
            this.textfieldModel_.selectRange({start: delStart, end: delEnd});
          }
          this.textfieldModel_.delete();
        }
      }
    }
    this.lastInputSelection_ = this.textfieldModel_.selection;
    this.updateEditHistoryState_();
  }

  /**
   * Records the IME composition that just ended in `textfieldModel_` as one
   * edit, which undo reverts to the text and selection from before it.
   */
  private recordComposition_() {
    // `textfieldModel_` and `lastInputSelection_` aren't updated while
    // composing, so they normally have the text and the selection that the
    // composition replaced. The selection can extend past the text into inline
    // autocompletion.
    const length = this.textfieldModel_.text.length;
    const {start, end} = this.lastInputSelection_;
    this.textfieldModel_.selectRange({
      start: Math.min(start, end, length),
      end: Math.min(Math.max(start, end), length),
    });
    this.textfieldModel_.replaceAllText(this.lastInputText_);
    this.lastInputSelection_ = this.textfieldModel_.selection;
    this.updateEditHistoryState_();
  }

  protected onSearchboxInputTextUpdated_(e: CustomEvent<{
    value: string,
    previousText: string,
    isComposing: boolean,
    event?: Event,
  }>) {
    let javascriptStripped = false;
    if (!e.detail.isComposing &&
        this.shouldStripJavascriptScheme_(e.detail.previousText)) {
      const stripped = stripJavascriptSchemas(e.detail.value);
      // Check `stripJavascriptSchemas()` actually did something; it may not
      // have if e.g. the user clobbered the 'javascript:' prefix itself.
      if (stripped !== e.detail.value) {
        // Adjust cursor. Necessary if e.g. the cursor moved to somewhere other
        // than the end of the input before making the 1st edit after accepting
        // inline autocompletion.
        const input = this.getInputElement().inputElement;
        const removed = e.detail.value.length - stripped.length;
        const start = Math.max(0, (input.selectionStart ?? 0) - removed);
        const end = Math.max(0, (input.selectionEnd ?? 0) - removed);

        this.getInputElement().setInput({
          text: stripped,
          inline: '',
          isDeletingInput: this.getInputElement().isDeletingInput(),
        });
        this.getInputElement().setSelectionRange(start, end);
        e.detail.value = stripped;

        // Record the edit and the strip together, so undo goes back to the text
        // before accepting. `updateTextfieldModel_()` can't record it; it
        // infers the edit from the old and new text lengths.
        this.textfieldModel_.replaceAllText(stripped, end);
        this.lastInputSelection_ = this.textfieldModel_.selection;
        this.updateEditHistoryState_();
        javascriptStripped = true;
      }
    }

    const wasUserInputInProgress = this.userInputInProgress_;
    this.selectAllOnMouseRelease_ = false;
    this.queryZpsOnMouseRelease_ = false;
    this.userInputInProgress_ = true;
    this.hasUserInput_ = !!e.detail.value.trim();
    this.hasDirectUserDomInput_ = true;

    // The end of a composition is recorded by `recordComposition_()`.
    if (!(e.detail.event instanceof CompositionEvent) && !javascriptStripped) {
      this.updateTextfieldModel_(e.detail.value, e.detail.isComposing);
    }
    this.lastInputText_ = e.detail.value;

    this.updateAimButtonCollapse_();

    if (this.isInputCleared_(e.detail.value)) {
      // Notify the backend when the user clears all input (`onInputCleared`) so
      // it knows the draft was manually cleared and can revert empty drafts on
      // tab switch (restoring the permanent URL instead of a blank string).
      this.lastSelectedMatch_ = null;
      if (!wasUserInputInProgress && this.hasReceivedInitialInputState_) {
        // Deleting all of the permanent text at once (e.g. selecting the URL
        // and pressing Backspace) shows zero-prefix suggestions instead of
        // closing the dropdown, like
        // `OmniboxEditModel::StartZeroSuggestRequest()` does for the Views
        // omnibox.
        const isQueryPending = this.activeQueryId !== -1 && !this.result;
        if (this.dropdownIsVisible || isQueryPending) {
          // Like the Views omnibox, keep the visible (or pending) zero-prefix
          // suggestions rather than querying them again. Since the input is
          // now empty, they must not restore the deleted text.
          this.lastQueriedInput = '';
        } else {
          this.queryAutocomplete(
              '', /*preventInlineAutocomplete=*/ false, /*isOnFocus=*/ true);
        }
      } else {
        this.queryAutocompleteForClearedInput_();
      }
      this.popupPageHandler_.onInputCleared(this.currentSequenceNum_);
    } else if (this.hasReceivedInitialInputState_) {
      this.onSearchboxInputTextUpdated(e);
    }
    // `updated()` doesn't run if e.g. only whitespace was deleted.
    this.maybeRequestAimHint_();
  }

  override onInputWrapperFocusout(e: FocusEvent) {
    // When focus leaves the WebUI DOM (e.g. to native window or during ESC key
    // handling on Linux), `relatedTarget` is null. Focus loss to external
    // targets is managed by C++ (OmniboxPopupFullPresenter) via
    // `SetFocus(false)` Mojo IPC.
    if (e.relatedTarget === null) {
      return;
    }

    const newlyFocusedEl = e.relatedTarget as Element;
    // Note: super.onInputWrapperFocusout calls
    // this.pageHandler().onFocusChanged(false), which dispatches to
    // searchboxPageHandler_.onFocusChanged(false) via our pageHandler()
    // override.
    super.onInputWrapperFocusout(e);

    const isOutside = !this.getWrapperElement().contains(newlyFocusedEl);
    if (isOutside) {
      this.textfieldModel_.commitCurrentEdit();
      this.handleFocusLost_();
    }
  }

  protected onVoiceSearchClick_() {
    this.dispatchEvent(new Event('open-voice-search'));
  }

  protected onLensSearchClick_() {
    this.dropdownIsVisible = false;
    this.dispatchEvent(new Event('open-lens-search'));
  }

  protected onComposeClick_(e: CustomEvent<ComposeClickEventDetail>) {
    // Clear autocomplete matches so they don't resurface when transitioning
    // back from the AIM popup to the full popup.
    this.clearAutocompleteMatches();
    this.popupPageHandler_.openAimPopup(e.detail?.viaKeyboard || false);
  }

  protected onHasSecondarySideChanged_(e: CustomEvent<{value: boolean}>) {
    this.hasSecondarySide = e.detail.value;
  }

  private onCanShowSecondarySideChanged_(e: MediaQueryListEvent) {
    this.canShowSecondarySide = e.matches;
  }

  private onBeforeInput_(e: InputEvent) {
    if (e.inputType === 'historyUndo') {
      e.preventDefault();
      this.undo_();
    } else if (e.inputType === 'historyRedo') {
      e.preventDefault();
      this.redo_();
    } else if (
        e.inputType === 'insertFromDrop' || e.inputType === 'deleteByDrag') {
      // A drop Blink handles first selects where it inserts or deletes text,
      // e.g. the drop point, but `selectionchange` is only dispatched later.
      // Record the selection, so that `updateTextfieldModel_()` applies the
      // edit where it happens.
      const input = this.getInputElement().inputElement;
      this.lastInputSelection_ = {
        start: input.selectionStart ?? 0,
        end: input.selectionEnd ?? 0,
      };
    }
  }

  private undo_(): boolean {
    return this.undoRedoInternal_(/*isRedo=*/ false);
  }

  private redo_(): boolean {
    return this.undoRedoInternal_(/*isRedo=*/ true);
  }

  private undoRedoInternal_(isRedo: boolean): boolean {
    const result =
        isRedo ? this.textfieldModel_.redo() : this.textfieldModel_.undo();
    if (!result) {
      return false;
    }

    this.isUndoRedo_ = true;
    try {
      this.userInputInProgress_ = true;
      this.hasUserInput_ = !!result.text.trim();
      this.lastInputText_ = result.text;
      this.lastInputSelection_ = result.selection;

      const inputEl = this.getInputElement();
      inputEl.setInput({text: result.text, inline: '', isDeletingInput: false});
      inputEl.setSelectionRange(result.selection.start, result.selection.end);
      if (this.multiLineEnabled ||
          (result.selection.start === result.text.length &&
           result.selection.end === result.text.length)) {
        inputEl.scrollToEnd();
      } else if (result.selection.start === result.selection.end) {
        this.scrollOffsetIntoView_(
            result.selection.end, inputEl.inputElement.scrollLeft);
      }

      if (this.isInputCleared_(result.text)) {
        this.queryAutocompleteForClearedInput_();
        this.popupPageHandler_.onInputCleared(this.currentSequenceNum_);
      } else {
        this.queryAutocomplete(
            result.text, /*preventInlineAutocomplete=*/ false,
            /*isOnFocus=*/ false);
      }
      this.updateEditHistoryState_();
    } finally {
      this.isUndoRedo_ = false;
    }
    return true;
  }

  private updateEditHistoryState_() {
    this.popupPageHandler_.setEditHistoryState(
        this.textfieldModel_.canUndo(), this.textfieldModel_.canRedo());
  }

  /**
   * Returns true if any popup element or match row is currently selected.
   */
  private get hasSelection_(): boolean {
    return !selectionsEqual(this.selection, kDefaultSelection);
  }

  /**
   * Returns whether to strip a "javascript:" scheme from the input text when
   * it's edited. Sometimes, the omnibox auto-populates 'javascript:'; e.g. by
   * accepting inline autocompletion or arrowing to a search suggestion.
   * Executing javascript code unintentionally is unsafe, so catch these cases.
   */
  // LINT.IfChange(StripUntypedJavascriptScheme)
  private shouldStripJavascriptScheme_(prev: string): boolean {
    // If, e.g.:
    // 1. The user typed 'jav',
    // 2. Then right arrowed to accept inline autocompletion or down arrowed to
    //    another suggestion like "javascript:alert('hi')",
    // 3. Then typed ';'.
    // Then:
    // - `typed` will hold 'jav'; that's what the user actually typed.
    // - `prev` will hold "javascript:alert('hi')"; that's what the user last
    //   saw in the input before their current edit.
    const typed = this.lastQueriedInput;

    // Return false if there was no auto-populated 'javascript:'. `typed` is
    // null if the matches were cleared, e.g. on blur or Escape; then the match
    // below decides.
    const hasJavascriptScheme = (text: string) =>
        stripJavascriptSchemas(text) !== text;
    if (!hasJavascriptScheme(prev) ||
        (typed !== null && hasJavascriptScheme(typed))) {
      return false;
    }

    // After blur or Escape, this is the last selected match that populated
    // the input.
    const match = this.computeSelectedMatchForInput_();

    // Check if the auto-populated 'javascript:' is allowed; i.e. if it's from
    // the actual URL, not from a search query or page title. This will
    // incorrectly strip 'javascript:', e.g., in cases where the user typed
    // 'javascript:query', got a default search suggestion, and then blurred &
    // refocused the omnibox. That's an acceptably rare edge case.
    return !match || prev !== match.fillIntoEdit ||
        !match.destinationUrl.startsWith('javascript:');
  }
  // LINT.ThenChange(//components/omnibox/browser/searchbox_utils.cc:StripUntypedJavascriptScheme)

  override async handleKeyNavigation(e: KeyboardEvent) {
    // Ignore key navigation (including ESC) during active IME text composition
    // (e.g. Japanese/Chinese/Korean) so the OS IME engine handles the key
    // first.
    if (e.isComposing) {
      return;
    }

    if (e.key === 'Escape') {
      e.preventDefault();
      this.handleEscapeKey_();
      this.updateAimButtonCollapse_();
      return;
    }

    if (!this.dropdownIsVisible &&
        (e.key === 'ArrowUp' || e.key === 'ArrowDown') &&
        !this.getInputElement()?.isMultiline() && !this.userInputInProgress_) {
      this.userInputInProgress_ = true;
      this.popupPageHandler_.startUserInput(this.currentSequenceNum_);
    }

    if (e.key === 'Enter' && !this.hasSelection_) {
      // On an open page where no suggestion match is highlighted, submit the
      // verbatim input text (or reload the permanent URL).
      e.preventDefault();
      if (!this.inKeywordMode && e.ctrlKey &&
          this.controlKeyState === ControlKeyState.DOWN) {
        this.openCtrlEnterMatch(-1, e);
      } else {
        this.pageHandler().openAutocompleteMatch(
            /*resultSequenceId=*/ this.result?.sequenceId ?? 0,
            /*line=*/ -1,
            /*url=*/ '',
            /*areMatchesShowing=*/ this.dropdownIsVisible,
            /*mouseButton=*/ 0, {
              altKey: e.altKey,
              ctrlKey: e.ctrlKey,
              metaKey: e.metaKey,
              shiftKey: e.shiftKey,
            },
            /*viaKeyboard=*/ true);
      }
      return;
    }

    if (e.key === 'Tab') {
      if (e.ctrlKey || e.altKey && e.metaKey) {
        return;
      }
      const isShift = e.shiftKey;
      const isAimButtonFocused = this.isAiModeVirtualFocused() ||
          this.shadowRoot?.activeElement === this.$.composeButton;
      const isInputFocused = this.$.input === this.shadowRoot?.activeElement;

      if (this.dropdownIsVisible) {
        await super.handleKeyNavigation(e);
        return;
      }

      if (isAimButtonFocused) {
        e.preventDefault();
        this.setSelection(kDefaultSelection);
        if (isShift) {
          // Shift+Tab from AIM button moves focus back to the omnibox input.
          this.getInputElement().focus();
          return;
        }
        // If dropdown is closed / no suggestions, advance focus out of the
        // omnibox.
        this.popupPageHandler_.advanceFocus(/*reverse=*/ false);
        return;
      }

      if (isInputFocused) {
        if (!isShift) {
          e.preventDefault();
          // Forward Tab from input: always focus the AIM button first if
          // visible.
          if (this.aimButtonVisible_) {
            this.$.composeButton.focus();
            return;
          }

          // Advance focus out of the omnibox.
          this.popupPageHandler_.advanceFocus(/*reverse=*/ false);
          return;
        }

        // Shift+Tab from input:
        e.preventDefault();

        // Advance focus backwards out
        // of the omnibox (e.g. to the Reload button).
        this.popupPageHandler_.advanceFocus(/*reverse=*/ true);
        return;
      }
    }

    await super.handleKeyNavigation(e);
  }

  private handleEscapeKey_() {
    const inputEl = this.getInputElement();

    // Stage 1 (`kRevertTemporaryText`): If temporary text is active (a match
    // other than the default match is selected, or a button/action is
    // highlighted), restores the typed query and resets the selection to the
    // initial line: the default match, or no match if there is none (e.g.
    // zero-prefix suggestions). Dropdown stays open and focus stays in
    // Omnibox.
    // The initial line is the default match if there is one, else none (e.g.
    // zero-prefix suggestions), like
    // `OmniboxEditModel::IsPopupSelectionOnInitialLine()`.
    const hasDefaultMatch =
        !!this.result?.matches?.[0]?.allowedToBeDefaultMatch;
    const initialSelection: OmniboxPopupSelection = hasDefaultMatch ?
        {line: 0, state: SelectionLineState.kNormal, actionIndex: 0} :
        kDefaultSelection;
    // Any selection other than `initialSelection` (another match, or a
    // highlighted button/action) unwinds in Stage 1.
    const hasTemporaryText = !selectionsEqual(this.selection, initialSelection);
    if (this.dropdownIsVisible && hasTemporaryText) {
      this.setSelection(initialSelection);
      // Revert the edit model the same way.
      this.popupPageHandler_.revertTemporaryText(this.currentSequenceNum_);
      const defaultMatch =
          hasDefaultMatch ? (this.result?.matches?.[0] ?? null) : null;
      const typedText = this.lastQueriedInput ?? '';
      const applyAutocompletion =
          defaultMatch && !this.suppressDefaultMatchAutocompletion_;
      const inlineText =
          applyAutocompletion ? defaultMatch.inlineAutocompletion : '';
      this.fullUrlShown_ = false;
      inputEl.setInput({
        text: typedText,
        inline: inlineText,
        additionalText: applyAutocompletion ? defaultMatch.additionalText : '',
        moveCursorToEnd: inlineText.length === 0,
      });
      // Narrate the restored selection rather than the restored input text.
      inputEl.setSelectionA11yLabel(
          this.getSelectionA11yLabel(defaultMatch, initialSelection));
      this.updateUrlEmphasisFromMatch_();
      this.popupPageHandler_.logEscapeAction(
          OmniboxEscapeAction.kRevertTemporaryText);
      return;
    }

    // Stage 2 (`kClosePopup`): Closes suggestion popup dropdown. Typed input
    // and focus remain in Omnibox.
    if (this.dropdownIsVisible) {
      this.clearAutocompleteMatches();
      this.popupPageHandler_.logEscapeAction(OmniboxEscapeAction.kClosePopup);
      return;
    }

    // Stage 3 (`kClearUserInput`): Reverts text to permanent page URL and
    // selects all text (or closes UI if already empty on NTP). Focus stays in
    // Omnibox.
    const isInputDirty = this.userInputInProgress_ ||
        this.keywordModeManager.isInKeywordMode ||
        inputEl.inputElement.value !==
            (this.fullUrlShown_ ? this.fullUrl_ : this.permanentDisplayText_);
    if (isInputDirty) {
      const wasAlreadyEmpty = inputEl.inputElement.value.length === 0 &&
          !this.keywordModeManager.isInKeywordMode;
      const restoredText = this.permanentDisplayText_;
      this.fullUrlShown_ = false;
      this.keywordModeManager.exit();
      // Return accessibility focus from any offscreen selection label back to
      // the input so screen readers narrate the restored URL.
      inputEl.setSelectionA11yLabel('');
      inputEl.setInput({
        text: restoredText,
        inline: '',
      });
      inputEl.urlEmphasis = restoredText ? this.urlEmphasis_ : null;
      inputEl.select();
      this.userInputInProgress_ = false;
      this.lastSelectedMatch_ = null;
      this.popupPageHandler_.revert(this.currentSequenceNum_);
      this.popupPageHandler_.logEscapeAction(
          OmniboxEscapeAction.kClearUserInput);
      // If restoring an empty permanent URL (e.g. on NTP) when input was
      // already empty, also close the UI to avoid an invisible "" -> ""
      // update.
      if (restoredText.length === 0 && wasAlreadyEmpty) {
        inputEl.blur();
        this.popupPageHandler_.closeUI();
      }
      return;
    }

    // Stage 4 (`kBlur`): Reverts selection, blurs omnibox and closes UI,
    // returning focus to Web Contents.
    this.popupPageHandler_.revert(this.currentSequenceNum_);
    inputEl.blur();
    this.popupPageHandler_.closeUI();
    this.popupPageHandler_.logEscapeAction(OmniboxEscapeAction.kBlur);
    return;
  }

  /**
   * Helper function to measure the rendered pixel width of a text string,
   * using a cached off-screen Canvas 2D context to avoid layout flushes during
   * resize.
   */
  private getTextWidth_(text: string, element: HTMLElement): number {
    if (!text) {
      return 0;
    }

    if (!this.canvasContext_) {
      const canvas = document.createElement('canvas');
      this.canvasContext_ = canvas.getContext('2d');
    }

    if (!this.inputFontStyle_) {
      const computedStyle = window.getComputedStyle(element);
      this.inputFontStyle_ = `${computedStyle.fontWeight} ${
          computedStyle.fontSize} ${computedStyle.fontFamily}`;
    }

    this.canvasContext_!.font = this.inputFontStyle_;
    return this.canvasContext_!.measureText(text).width;
  }

  private updateAimButtonCollapse_() {
    if (!this.aimButtonVisible_) {
      this.aimButtonIconOnly_ = false;
      return;
    }

    // Capture the latest "expanded" AIM button width.
    if (!this.aimButtonIconOnly_) {
      this.expandedAimButtonWidth_ = this.$.composeButton.offsetWidth;
    }

    const input = this.$.input.inputElement;

    // Collapse AIM button to icon-only variant when input text overflows
    // visible bounds.
    if (input.scrollWidth > input.clientWidth) {
      this.aimButtonIconOnly_ = true;
      return;
    }

    if (this.aimButtonIconOnly_) {
      const text = input.value;
      // If input text is empty, always render the "expanded" variant.
      if (!text) {
        this.aimButtonIconOnly_ = false;
        return;
      }
      const textWidth = this.getTextWidth_(text, input);
      const expandedWidth = this.expandedAimButtonWidth_ || 104;
      const collapsedWidth = this.$.composeButton.offsetWidth || 24;
      // If non-empty input text can fit comfortably alongside the "expanded"
      // AIM button, then render the "expanded" variant.
      // NOTE: `threshold` uses a 4px safety margin in order to limit any
      // potential layout thrashing (i.e. infinite expand/collapse loop).
      const threshold = (expandedWidth - collapsedWidth) + 4;
      if (textWidth < input.clientWidth - threshold) {
        this.aimButtonIconOnly_ = false;
      }
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'omnibox-popup-searchbox': OmniboxPopupSearchboxElement;
  }
}

customElements.define(
    OmniboxPopupSearchboxElement.is, OmniboxPopupSearchboxElement);
