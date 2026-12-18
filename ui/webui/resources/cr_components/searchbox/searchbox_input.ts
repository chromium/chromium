// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import './searchbox_icon.js';

import {I18nMixinLit} from '//resources/cr_elements/i18n_mixin_lit.js';
import {assert, assertNotReachedCase} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {MetricsReporterImpl} from '//resources/js/metrics_reporter/metrics_reporter.js';
import {hasKeyModifiers} from '//resources/js/util.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import {KeywordType, UrlDeemphasisMode} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {AutocompleteMatch, InputKeywordModel, UrlEmphasis} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {Range as MojomRange} from '//resources/mojo/ui/gfx/range/mojom/range.mojom-webui.js';

import type {SearchboxIconElement} from './searchbox_icon.js';
import {getCss} from './searchbox_input.css.js';
import {getHtml} from './searchbox_input.html.js';
import {afterNextPaint, markOnce} from './utils.js';

// Register --placeholder-opacity as type <number> so that we can animate it.
CSS.registerProperty({
  name: '--placeholder-opacity',
  syntax: '<number>',
  initialValue: '1',
  inherits: true,
});

const MULTILINE_INPUT_HEIGHT_THRESHOLD = 48;

export interface Input {
  text: string;
  inline: string;
}

export interface InputUpdate {
  text?: string;
  inline?: string;
  /**
   * Text shown after `text` and `inline` (e.g. " - example.com/page" when
   * inline autocompleting the title of that page; see
   * `AutocompleteMatch.additionalText`). Unlike `text` and `inline`, it is
   * cleared by any update that doesn't set it, since it only describes the
   * default match while the input shows that match. It's only painted by the
   * #mirror, so it's only shown if `urlEmphasisEnabled` is set (currently only
   * by the full WebUI omnibox popup).
   */
  additionalText?: string;
  moveCursorToEnd?: boolean;
  isDeletingInput?: boolean;
  isMatchPreview?: boolean;
}

/**
 * Adjusts `range` for an edit spanning `[editStart, editEnd)` with
 * `lengthChange`, or returns null if the edit invalidates it. When
 * `allowResize` is true (for `hostRange`), edits contained inside `range` grow
 * or shrink `range.end` by `lengthChange`; otherwise (for `schemeRange`),
 * overlapping edits return null.
 */
function adjustRangeForEdit(
    range: MojomRange|null, editStart: number, editEnd: number,
    lengthChange: number, allowResize: boolean): MojomRange|null {
  if (!range) {
    return null;
  }
  // Edit is contained within `range`.
  if (allowResize && editStart >= range.start && editEnd <= range.end) {
    const newEnd = range.end + lengthChange;
    return newEnd > range.start ? {start: range.start, end: newEnd} : null;
  }
  // Edit is strictly before `range`.
  if (editEnd <= range.start) {
    return {start: range.start + lengthChange, end: range.end + lengthChange};
  }
  // Edit is strictly after `range`.
  if (editStart >= range.end) {
    return range;
  }
  // Edit overlaps `range`.
  return null;
}

/**
 * Adjusts `emphasis`, originally computed by the browser for `oldText`, to
 * reflect `newText`. This bridges the async gap until the browser sends the
 * emphasis for `newText`.
 */
export function adjustUrlEmphasisForEdit(
    emphasis: UrlEmphasis|null, oldText: string, newText: string): UrlEmphasis|
    null {
  if (oldText === newText) {
    return emphasis;
  }
  // Only URLs get emphasis.
  if (!emphasis?.textIsUrl) {
    return null;
  }

  // Compute the edit position in terms of the `oldText` indexes.
  const minLength = Math.min(oldText.length, newText.length);
  let editStart = 0;
  while (editStart < minLength && oldText[editStart] === newText[editStart]) {
    editStart++;
  }
  const lengthChange = newText.length - oldText.length;
  let editEnd = oldText.length;
  while (editEnd > editStart && editEnd + lengthChange > editStart &&
         oldText[editEnd - 1] === newText[editEnd + lengthChange - 1]) {
    editEnd--;
  }

  // Editing scheme will possibly invalidate it, so `allowResize` is false.
  const schemeRange = adjustRangeForEdit(
      emphasis.schemeRange, editStart, editEnd, lengthChange,
      /*allowResize=*/ false);
  // Editing host will not invalidate it, so `allowResize` is true.
  const hostRange = adjustRangeForEdit(
      emphasis.hostRange, editStart, editEnd, lengthChange,
      /*allowResize=*/ true);

  // Bail if the edit invalidated the component that `deemphasisMode` depends
  // on. Otherwise `updateMirror_()` would apply base deemphasis to the whole
  // text.
  switch (emphasis.deemphasisMode) {
    case UrlDeemphasisMode.kAllButScheme:
    case UrlDeemphasisMode.kEverything:
      if (!schemeRange) {
        return null;
      }
      break;
    case UrlDeemphasisMode.kAllButHost:
      if (!hostRange) {
        return null;
      }
      break;
    case UrlDeemphasisMode.kNothing:
      break;
    default:
      assertNotReachedCase(emphasis.deemphasisMode);
  }

  return {
    ...emphasis,
    schemeRange,
    hostRange,
    // Security styling isn't shown on user edited text.
    schemeStrikeThrough: false,
    schemeDangerous: false,
  };
}

const SearchboxInputElementBase = I18nMixinLit(CrLitElement);

export interface SearchboxInputElement {
  $: {
    icon: SearchboxIconElement,
    mirrorContainer: HTMLElement,
    selectionListbox: HTMLElement,
  };
}

export class SearchboxInputElement extends SearchboxInputElementBase {
  static get is() {
    return 'cr-searchbox-input';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      dropdownIsVisible: {type: Boolean, reflect: true},
      multiLineEnabled: {type: Boolean, reflect: true},
      clipSelectionListbox:
          {type: Boolean, reflect: true, attribute: 'clip-selection-listbox'},
      singleLineOnInlineAutocomplete: {type: Boolean},
      forceSingleLine_:
          {type: Boolean, reflect: true, attribute: 'force-single-line'},
      showEllipsis_: {type: Boolean, reflect: true, attribute: 'show-ellipsis'},
      hasInlineSelection_:
          {type: Boolean, reflect: true, attribute: 'has-inline-selection'},
      isComposing_: {type: Boolean, reflect: true, attribute: 'composing'},
      placeholderText: {type: String},
      searchboxAriaDescription: {type: String},
      searchboxAriaLabel: {type: String},
      /** What screen readers read as the placeholder if there is none. */
      searchboxAriaPlaceholder: {type: String},
      searchboxIcon: {type: String},
      selectedMatch: {type: Object},
      /**
       * The URL of the current webpage when focused in the searchbox before
       * typing, used to load the page's favicon. Empty when typing, on the NTP,
       * or for consumers that do not provide a page URL.
       */
      pageUrl: {type: String},
      inputKeywordModel: {type: Object},
      inputHasMatches: {type: Boolean},
      allowFilePaste: {type: Boolean},
      urlEmphasisEnabled: {type: Boolean, reflect: true},
      urlEmphasis: {type: Object},
      /**
       * The kind of text the input expects, for IMEs and software keyboards.
       * If set, it's the `inputmode` of a `type="text"` input: Windows treats
       * `type="search"` as a search field, and `type="url"` strips whitespace.
       * Otherwise, the input is a search field.
       */
      textInputType: {type: String},
    };
  }

  accessor dropdownIsVisible: boolean = false;
  accessor multiLineEnabled: boolean = false;
  accessor clipSelectionListbox: boolean = false;
  accessor singleLineOnInlineAutocomplete: boolean = false;
  accessor forceSingleLine_: boolean = false;
  accessor showEllipsis_: boolean = false;
  accessor hasInlineSelection_: boolean = false;
  // Whether an IME composition is active in `#input`.
  accessor isComposing_: boolean = false;
  accessor placeholderText: string|undefined = undefined;
  accessor searchboxAriaDescription: string = '';
  accessor searchboxAriaLabel: string = '';
  accessor searchboxAriaPlaceholder: string = '';
  accessor searchboxIcon: string = '';
  accessor selectedMatch: AutocompleteMatch|null = null;
  accessor pageUrl: string = '';
  accessor inputKeywordModel: InputKeywordModel|null = null;
  accessor inputHasMatches: boolean = false;
  accessor allowFilePaste: boolean = false;
  accessor urlEmphasisEnabled: boolean = false;
  accessor urlEmphasis: UrlEmphasis|null = null;
  accessor textInputType: ''|'url'|'search' = '';

  private lastInput_: Input = {text: '', inline: ''};
  // Computed CSS `direction` of `#input` after the last `updateMirror_()`, or
  // empty while `#input` has no text (so it re-reads inherited UI direction).
  private lastInputDirection_: string = '';
  // See `InputUpdate.additionalText`. Rendered by the #mirror.
  private additionalText_: string = '';
  private lastUserInput_: string = '';
  private isDeletingInput_: boolean = false;
  private pastedInInput_: boolean = false;
  // Whether `#input` lost focus since it last gained it, or `blur()` is
  // blurring it.
  private inputBlurred_: boolean = false;
  private resizeObserver_: ResizeObserver|null = null;
  private onDocumentSelectionChangeBound_ = () => this.updateEllipsisState_();

  override connectedCallback() {
    super.connectedCallback();
    document.addEventListener(
        'selectionchange', this.onDocumentSelectionChangeBound_);
    this.setupResizeObserver_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();

    document.removeEventListener(
        'selectionchange', this.onDocumentSelectionChangeBound_);
    if (this.resizeObserver_) {
      this.resizeObserver_.disconnect();
      this.resizeObserver_ = null;
    }
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('inputKeywordModel')) {
      this.toggleAttribute('in-keyword-mode', this.inKeywordMode_());
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.setupResizeObserver_();
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    if (changedProperties.has('selectedMatch') ||
        changedProperties.has('urlEmphasisEnabled') ||
        changedProperties.has('urlEmphasis')) {
      this.updateMirror_();
    }
  }

  private setupResizeObserver_() {
    if (!this.resizeObserver_) {
      this.resizeObserver_ = new ResizeObserver(() => {
        this.updateEllipsisState_();
      });
    }
    const input =
        this.shadowRoot.querySelector<HTMLInputElement|HTMLTextAreaElement>(
            '#input');
    if (input) {
      this.resizeObserver_.observe(input);
    }
  }

  get inputElement(): HTMLInputElement|HTMLTextAreaElement {
    const input =
        this.shadowRoot.querySelector<HTMLInputElement|HTMLTextAreaElement>(
            '#input');
    assert(input);
    return input;
  }

  override focus() {
    const input =
        this.shadowRoot.querySelector<HTMLInputElement|HTMLTextAreaElement>(
            '#input');
    assert(input);
    input.focus();
  }

  override blur() {
    const input =
        this.shadowRoot.querySelector<HTMLInputElement|HTMLTextAreaElement>(
            '#input');
    assert(input);
    // Set before blurring, since Blink ends any composition before 'blur'.
    this.inputBlurred_ = true;
    input.blur();
  }

  select() {
    const input =
        this.shadowRoot.querySelector<HTMLInputElement|HTMLTextAreaElement>(
            '#input');
    assert(input);
    input.select();
  }

  setSelectionRange(
      start: number|null, end: number|null,
      direction?: 'forward'|'backward'|'none') {
    const input =
        this.shadowRoot.querySelector<HTMLInputElement|HTMLTextAreaElement>(
            '#input');
    assert(input);
    input.setSelectionRange(start, end, direction);
  }

  /**
   * Scrolls `#input` (and `#mirror`, if enabled) to the end of its text.
   * Single-line RTL inputs scroll towards their end with negative offsets.
   */
  scrollToEnd() {
    const input = this.inputElement;
    if (this.multiLineEnabled) {
      input.scrollTop = input.scrollHeight;
      return;
    }
    const isRtl = getComputedStyle(input).direction === 'rtl';
    input.scrollLeft = isRtl ? -input.scrollWidth : input.scrollWidth;
    if (this.urlEmphasisEnabled) {
      const mirror = this.shadowRoot?.getElementById('mirror');
      if (mirror) {
        mirror.scrollLeft = input.scrollLeft;
      }
    }
  }

  getInputValue(): string {
    const input =
        this.shadowRoot.querySelector<HTMLInputElement|HTMLTextAreaElement>(
            '#input');
    assert(input);
    return input.value;
  }

  setInputText(text: string) {
    markOnce('SearchboxInputElement::setInputText:StartupStart');
    this.updateInput_({text, inline: ''});
    if (markOnce('SearchboxInputElement::setInputText:StartupEnd')) {
      // Records a user timing mark after the initial startup input text has
      // been painted and presented to the display.
      afterNextPaint(() => {
        markOnce('SearchboxInputElement::setInputText:StartupRendered');
      });
    }
  }

  setInput(update: InputUpdate) {
    this.updateInput_(update);
  }

  lastInput(): Input {
    return this.lastInput_;
  }

  /** Returns whether the last input update deleted text. */
  isDeletingInput(): boolean {
    return this.isDeletingInput_;
  }

  /** Returns the additional text (see `InputUpdate.additionalText`). */
  additionalText(): string {
    return this.additionalText_;
  }

  /**
   * Clears the additional text (see `InputUpdate.additionalText`). Called when
   * the dropdown closes, since that can change the default match, matching
   * the native omnibox (see `OmniboxController::OnResultChanged()`).
   */
  clearAdditionalText() {
    if (!this.additionalText_) {
      return;
    }
    this.additionalText_ = '';
    this.updateMirror_();
  }

  /**
   * While a selection is active, the input's value previews it. Screen readers
   * narrate that value change, drowning out the selection's own label. Like the
   * WebUI toolbar's readonly omnibox, this distracts them from the input by
   * pointing aria-activedescendant at an offscreen element, here an option
   * holding the label, so the label is what they narrate, and what braille
   * displays and VoiceOver's "read current item" present while the selection
   * lasts. This is the only narration of selection changes, so callers must
   * not announce the label by other means too. Pass an empty string to narrate
   * the input itself again, e.g. when the user edits.
   *
   * Pointing aria-activedescendant at the option is reported to screen readers
   * as a focus change. It is an option of a listbox the combobox controls (see
   * the template) because, after a key press, VoiceOver re-anchors keyboard
   * focus on whatever it deems appropriate for the element it is told has
   * focus: for an option of the combobox's listbox that is the combobox itself,
   * a no-op; for a plain group it is the web area, which blurs the input and
   * closes the popup.
   *
   * Each label gets a new option, so every selection change reaches screen
   * readers the same way, whatever the user did last: as a focus change onto
   * an option that already holds its label, which they all narrate once.
   * Relabeling the focused option instead would be a name change, which
   * VoiceOver ignores but Orca narrates. Since a new option is never one screen
   * readers were told about, however accessibility tree updates are batched,
   * labels set before an update supersede each other, so rapid key presses
   * narrate only where they end up. Each replaced option is removed after the
   * paint that follows its replacement, so screen readers normally learn of
   * the removal in a later update than the focus change and don't see the
   * option they are on disappear; meanwhile, explicit positions keep each
   * option "1 of 1". Replaced options are unselected right away, though, so
   * the new option is the only one screen readers find selected when they
   * follow the listbox's selection, as Orca does, rather than its focus.
   */
  setSelectionA11yLabel(label: string) {
    const input = this.inputElement;
    const listbox = this.$.selectionListbox;
    if (!label) {
      input.ariaActiveDescendantElement = null;
      // Out of the accessibility tree altogether while there is no selection.
      listbox.hidden = true;
      listbox.replaceChildren();
      return;
    }
    const option = document.createElement('div');
    option.setAttribute('role', 'option');
    option.setAttribute('aria-selected', 'true');
    option.setAttribute('aria-posinset', '1');
    option.setAttribute('aria-setsize', '1');
    option.textContent = label;
    const replaced = Array.from(listbox.children);
    for (const old of replaced) {
      old.setAttribute('aria-selected', 'false');
    }
    listbox.append(option);
    // The listbox may enter the accessibility tree in the same update that
    // makes the option the active descendant.
    listbox.hidden = false;
    input.ariaActiveDescendantElement = option;
    if (replaced.length) {
      // Only the options replaced now: any replaced later stay until the paint
      // that follows their own replacement.
      afterNextPaint(() => {
        for (const old of replaced) {
          old.remove();
        }
      });
    }
  }

  isMultiline(): boolean {
    const input = this.shadowRoot.querySelector<HTMLElement>('#input');
    if (!input) {
      return false;
    }
    if (this.forceSingleLine_) {
      return false;
    }
    return this.multiLineEnabled &&
        input.scrollHeight > MULTILINE_INPUT_HEIGHT_THRESHOLD;
  }

  preventInlineAutocomplete(input: string) {
    const inputEl =
        this.shadowRoot.querySelector<HTMLInputElement|HTMLTextAreaElement>(
            '#input');
    const caretNotAtEnd =
        inputEl ? inputEl.selectionStart !== input.length : false;
    return this.isDeletingInput_ || this.pastedInInput_ || caretNotAtEnd;
  }

  /**
   * Whether `e` should accept the default match's URL that the additional
   * text shows (see `InputUpdate.additionalText`) as the input's text, like
   * ArrowRight and End accept inline autocompletion. That's only when the
   * default match isn't inline autocompleted (e.g. it matched the middle of a
   * page's title), so there is no inline autocompletion to accept instead, and
   * only when the key would otherwise do nothing: an unmodified ArrowRight or
   * End with the caret at the end of the text.
   */
  shouldAcceptAdditionalText(e: KeyboardEvent): boolean {
    // `urlEmphasisEnabled` is a prerequisite to showing `additionalText_`.
    // Searchbox inputs that don't enable `urlEmphasisEnabled` may still have
    // `additionalText_` present but invisible, so just checking the presence of
    // `additionalText_` isn't sufficient.
    if (!this.urlEmphasisEnabled || !this.additionalText_) {
      return false;
    }
    // Check, e.g., a searchbox button isn't focused.
    if (!e.composedPath().includes(this.inputElement) ||
        this.lastInput_.inline || e.isComposing || hasKeyModifiers(e) ||
        (e.key !== 'ArrowRight' && e.key !== 'End')) {
      return false;
    }
    const input = this.inputElement;
    return input.selectionStart === input.value.length &&
        input.selectionEnd === input.value.length;
  }

  //============================================================================
  // Event handlers
  //============================================================================

  protected onInputFocus_() {
    this.inputBlurred_ = false;
    this.updateEllipsisState_();
  }

  protected onInputBlur_() {
    this.inputBlurred_ = true;
    this.setSelectionA11yLabel('');
    this.updateEllipsisState_();
  }

  protected onInputCompositionstart_() {
    this.isComposing_ = true;
  }

  protected onInputCompositionend_(e: CompositionEvent) {
    this.isComposing_ = false;
    // A composition that ends because the input loses focus isn't committed by
    // the user.
    if (this.inputBlurred_) {
      return;
    }
    // Report the committed text again, as typed, e.g. so that it's inline
    // autocompleted: a composition's last 'input' event is still marked as
    // composing, and one that the browser ends (e.g. on a mouse press) has
    // none.
    this.fire('searchbox-input-text-updated', {
      value: this.inputElement.value,
      previousText: this.lastInput_.text,
      isComposing: false,
      event: e,
    });
  }

  protected onInputCopy_(e: ClipboardEvent) {
    this.onInputCutCopy_(e);
  }

  protected onInputCut_(e: ClipboardEvent) {
    this.onInputCutCopy_(e);
  }

  private onInputCutCopy_(e: ClipboardEvent) {
    const input =
        this.shadowRoot.querySelector<HTMLInputElement|HTMLTextAreaElement>(
            '#input')!;
    // Only handle cut/copy when input has content and it's all selected.
    if (!input.value || input.selectionStart !== 0 ||
        input.selectionEnd !== input.value.length || !this.inputHasMatches) {
      return;
    }

    if (this.selectedMatch && !this.selectedMatch.isSearchType) {
      e.clipboardData!.setData('text/plain', this.selectedMatch.destinationUrl);
      e.preventDefault();
      if (e.type === 'cut') {
        // Read before `updateInput_()` overwrites `lastInput_`.
        const previousText = this.lastInput_.text;
        this.updateInput_({text: '', inline: ''});
        this.fire('searchbox-input-text-updated', {
          value: '',
          previousText,
          isComposing: false,
          event: e,
        });
      }
    }
  }

  protected onInputInput_(e: InputEvent) {
    const input =
        this.shadowRoot.querySelector<HTMLInputElement|HTMLTextAreaElement>(
            '#input')!;
    const inputValue = input.value;
    const lastInputValue = this.lastInput_.text + this.lastInput_.inline;
    if (lastInputValue === inputValue) {
      return;
    }

    // The user is editing, so narrate the input itself.
    this.setSelectionA11yLabel('');
    // Read before `updateInput_()` overwrites `lastInput_`.
    const previousText = this.lastInput_.text;
    this.updateInput_({text: inputValue, inline: ''});
    // Record a user timing mark if the input has content.
    if (inputValue.length > 0 &&
        markOnce('SearchboxInputElement::onInputInput_:HasContent')) {
      // Records a user timing mark after the user's typed character echo and
      // trailing caret have been painted to the display.
      afterNextPaint(() => {
        markOnce('SearchboxInputElement::onInputInput_:ContentRendered');
      });
    }

    this.fire('searchbox-input-text-updated', {
      value: inputValue,
      previousText,
      isComposing: e.isComposing,
      event: e,
    });

    // If a character has been typed, mark 'CharTyped'. Otherwise clear it. If
    // 'CharTyped' mark already exists, there's a pending typed character for
    // which the results have not been painted yet. In that case, keep the
    // earlier mark.
    if (loadTimeData.getBoolean('reportMetrics')) {
      const charTyped = !this.isDeletingInput_ && !!inputValue.trim();
      const metricsReporter = MetricsReporterImpl.getInstance();
      if (charTyped) {
        if (!metricsReporter.hasLocalMark('CharTyped')) {
          metricsReporter.mark('CharTyped');
        }
      } else {
        metricsReporter.clearMark('CharTyped');
      }
    }

    this.pastedInInput_ = false;
  }

  protected onInputKeydown_(e: KeyboardEvent) {
    // The user is moving the caret, so narrate the input itself.
    if (['ArrowLeft', 'ArrowRight', 'Home', 'End'].includes(e.key)) {
      this.setSelectionA11yLabel('');
    }

    // Ignore this event during IME composition or if the input does not have
    // inline autocompletion.
    if (e.isComposing || !this.lastInput_.inline) {
      return;
    }

    const input =
        this.shadowRoot.querySelector<HTMLInputElement|HTMLTextAreaElement>(
            '#input')!;
    const inputValue = input.value;
    const inputSelection =
        inputValue.substring(input.selectionStart!, input.selectionEnd!);
    const lastInputValue = this.lastInput_.text + this.lastInput_.inline;
    // If the current input state (its value and selection) matches its last
    // state (text and inline autocompletion) and the user types the next
    // character in the inline autocompletion, stop the keydown event. Just move
    // the selection. This is needed to avoid flicker.
    if (inputSelection === this.lastInput_.inline &&
        inputValue === lastInputValue &&
        this.lastInput_.inline[0]!.toLocaleLowerCase() ===
            e.key.toLocaleLowerCase() &&
        !e.ctrlKey && !e.altKey && !e.metaKey) {
      // Read before `updateInput_()` overwrites `lastInput_`.
      const previousText = this.lastInput_.text;
      const text = this.lastInput_.text + e.key;
      assert(text);
      this.updateInput_({
        text: text,
        inline: this.lastInput_.inline.substr(1),
        // The input still shows the same default match.
        additionalText: this.additionalText_,
      });
      this.fire('searchbox-input-text-updated', {
        value: this.lastInput_.text,
        previousText,
        isComposing: false,
        event: e,
      });

      // If 'CharTyped' mark already exists, there's a pending typed character
      // for which the results have not been painted yet. In that case, keep the
      // earlier mark.
      if (loadTimeData.getBoolean('reportMetrics')) {
        const metricsReporter = MetricsReporterImpl.getInstance();
        if (!metricsReporter.hasLocalMark('CharTyped')) {
          metricsReporter.mark('CharTyped');
        }
      }
      // The above code already updated the text and selection. Prevent default
      // keydown handling muddling the updated state.
      e.preventDefault();
      // The above code already identified this is a text-changing keydown event
      // and fired 'searchbox-input-text-updated' to update state accordingly
      // text update. Prevent event bubbling from triggering other custom
      // keydown handlers treating this as a generic keydown event.
      e.stopPropagation();
    }
  }

  protected onInputKeyup_(e: KeyboardEvent) {
    if (e.key !== 'Tab') {
      return;
    }

    const input =
        this.shadowRoot.querySelector<HTMLInputElement|HTMLTextAreaElement>(
            '#input')!;
    // User is tabbing into the input element.
    this.fire(
        'input-focus-changed', {value: input.value, isOnFocus: !input.value});
  }

  protected onInputMousedown_(e: MouseEvent|null) {
    // Non-main (generally left) mouse clicks are ignored.
    if (e && e.button !== 0) {
      return;
    }
    const input =
        this.shadowRoot.querySelector<HTMLInputElement|HTMLTextAreaElement>(
            '#input')!;
    // The user is placing the caret, so narrate the input itself.
    this.setSelectionA11yLabel('');
    this.fire(
        'input-focus-changed', {value: input.value, isOnFocus: !input.value});
  }

  protected onInputPaste_(e: ClipboardEvent) {
    this.fire('searchbox-input-pasted');
    if (this.allowFilePaste && e.clipboardData?.files &&
        e.clipboardData.files.length > 0) {
      e.preventDefault();
      this.fire('searchbox-input-files-pasted', {
        files: e.clipboardData.files,
      });
      return;
    }
    this.pastedInInput_ = true;
  }

  /**
   * Updates the input state (text and inline autocompletion) with |update|.
   */
  private updateInput_(update: InputUpdate) {
    const newInput = Object.assign({}, this.lastInput_, update);
    const newInputValue = newInput.text + newInput.inline;
    const lastInputValue = this.lastInput_.text + this.lastInput_.inline;

    const isMatchPreview = update.isMatchPreview ?? false;
    if (!isMatchPreview) {
      this.lastUserInput_ = newInput.text;
    }

    // If the user has explicitly entered a multiline query (containing '\n'),
    // respect the user's multiline intent and do not force single-line mode.
    // Otherwise, clamp single-line queries with inline autocomplete or match
    // preview to a single line.
    const hasInlineAutocomplete = newInput.inline !== '';
    this.forceSingleLine_ = this.singleLineOnInlineAutocomplete &&
        (hasInlineAutocomplete || isMatchPreview) &&
        !this.lastUserInput_.includes('\n');

    const inlineDiffers = newInput.inline !== this.lastInput_.inline;
    const preserveSelection =
        !inlineDiffers && !update.moveCursorToEnd && !isMatchPreview;
    let needsSelectionUpdate = !preserveSelection;

    const input =
        this.shadowRoot.querySelector<HTMLInputElement|HTMLTextAreaElement>(
            '#input');
    const oldSelectionStart = input?.selectionStart || null;
    const oldSelectionEnd = input?.selectionEnd || null;

    if (input && newInputValue !== input.value) {
      input.value = newInputValue;
      needsSelectionUpdate = true;  // Setting .value blows away selection.
      // It also drops any composition, without a 'compositionend' event.
      this.isComposing_ = false;
    }

    let shouldScrollToEnd = false;
    if (input && newInputValue.trim() && needsSelectionUpdate) {
      // If the cursor is to be moved to the end (implies selection should not
      // be preserved), set the selection start to same as the selection end.
      input.selectionStart = preserveSelection       ? oldSelectionStart :
          (update.moveCursorToEnd || isMatchPreview) ? newInputValue.length :
                                                       newInput.text.length;
      input.selectionEnd =
          preserveSelection ? oldSelectionEnd : newInputValue.length;

      // Programmatic value and selection updates do not automatically scroll
      // the input element. Defer scrolling to the end until after
      // `updateMirror_()` updates `input.dir` so RTL inputs scroll to their
      // negative end offset. Like `updateMirror_()`, leave an unfocused input
      // with url emphasis at its start, where the #mirror elides its text (see
      // searchbox_input.css).
      shouldScrollToEnd = this.multiLineEnabled ||
          (input.selectionStart === newInputValue.length &&
           input.selectionEnd === newInputValue.length &&
           (!this.urlEmphasisEnabled ||
            this.shadowRoot?.activeElement === input));
    }

    this.isDeletingInput_ = update.isDeletingInput ??
        (lastInputValue.length > newInputValue.length &&
         lastInputValue.startsWith(newInputValue));
    if (newInputValue !== lastInputValue) {
      // The browser recomputes the emphasis asynchronously (see
      // `onAutocompleteResultChanged()`). Until then, try to carry over the
      // previous emphasis, to avoid flickering between null and proper
      // emphasis.
      this.urlEmphasis = adjustUrlEmphasisForEdit(
          this.urlEmphasis, lastInputValue, newInputValue);
    }
    this.setLastInput_(newInput);
    // Unlike `text` and `inline`, which `update` only overrides if it sets
    // them, the additional text is cleared unless `update` sets it (see
    // `InputUpdate.additionalText`).
    this.additionalText_ = update.additionalText ?? '';
    this.updateEllipsisState_();
    this.updateMirror_();
    if (shouldScrollToEnd) {
      this.scrollToEnd();
    }
  }

  private setLastInput_(newInput: Input) {
    const wasInputEmpty = !this.lastInput_.text.trim();
    this.lastInput_ = newInput;
    const isInputEmpty = !this.lastInput_.text.trim();
    if (wasInputEmpty !== isInputEmpty) {
      this.fire('searchbox-input-empty-changed', {value: isInputEmpty});
    }
  }

  /**
   * Updates the #mirror DOM overlay with styled spans to mirror the text in
   * <input> while applying URL component emphasis matching
   * OmniboxViewViews::EmphasizeURLComponents().
   */
  private updateMirror_() {
    if (!this.urlEmphasisEnabled) {
      return;
    }

    const mirror = this.shadowRoot?.getElementById('mirror');
    if (!mirror) {
      return;
    }

    mirror.textContent = '';
    mirror.classList.remove('dimmed', 'has-additional-text');
    // Combine user-entered text with inline autocomplete.
    const fullText = this.lastInput_.text + this.lastInput_.inline;
    if (!fullText) {
      mirror.dir = '';
      this.inputElement.dir = '';
      this.lastInputDirection_ = '';
      return;
    }

    const emphasis = this.urlEmphasis;
    const textIsUrl = emphasis?.textIsUrl ?? false;
    const deemphasisMode =
        emphasis?.deemphasisMode ?? UrlDeemphasisMode.kNothing;
    const schemeRange = emphasis?.schemeRange;
    const hostRange = emphasis?.hostRange;
    const hasScheme = !!schemeRange && schemeRange.end > schemeRange.start;
    const hasHost = !!hostRange && hostRange.end > hostRange.start;
    const schemeStrikeThrough = emphasis?.schemeStrikeThrough ?? false;
    const schemeDangerous = emphasis?.schemeDangerous ?? false;

    // Set directionality matching C++
    // `OmniboxViewViews::EmphasizeURLComponents()`
    // (`DIRECTIONALITY_AS_URL` for URLs, `DIRECTIONALITY_FROM_TEXT` for
    // queries).
    const input = this.inputElement;
    const prevDirection =
        this.lastInputDirection_ || getComputedStyle(input).direction;
    const dir = textIsUrl ? 'ltr' : 'auto';
    mirror.dir = dir;
    input.dir = dir;

    // While showing additional text (e.g. the URL of a page whose title is
    // inline autocompleted) after the text, as the native omnibox does with a
    // separate label in the location bar (see
    // `LocationBarView::SetOmniboxAdditionalText()`), the #mirror lays out the
    // text and the additional text in a row, so that the additional text is
    // elided to fit in the space left by the text (see searchbox_input.css).
    // The text is wrapped in #mirrorText, so that it's still laid out as a
    // whole, like the input's own text. The additional text isn't part of the
    // input's value, so it's only painted by the #mirror.
    let textContainer: HTMLElement = mirror;
    if (this.additionalText_) {
      mirror.classList.add('has-additional-text');
      textContainer = document.createElement('div');
      textContainer.id = 'mirrorText';
      mirror.appendChild(textContainer);
    }

    // Helper to create and append text spans to the text container.
    // Returns the created span, or null if `content` is empty.
    const createSpan =
        (content: string, emphasize: boolean): HTMLSpanElement|null => {
          if (!content) {
            return null;
          }
          const span = document.createElement('span');
          span.textContent = content;
          if (!emphasize) {
            span.classList.add('dimmed');
          }
          textContainer.appendChild(span);
          return span;
        };

    if (textIsUrl) {
      // The scheme does not necessarily start at 0: for view-source: and blob:
      // URLs, `AutocompleteInput::ParseForEmphasizeComponents()` returns the
      // range of the inner URL's scheme (e.g. "https" in
      // "view-source:https://example.com"), leaving a prefix before it.
      const schemeStart = hasScheme ? schemeRange.start : 0;
      const schemeEnd = hasScheme ? schemeRange.end : 0;
      const hostStart = hasHost ? hostRange.start : schemeEnd;
      const hostEnd = hasHost ? hostRange.end : hostStart;

      // Decompose URL into components: prefix, scheme, separator, host, and
      // path.
      const prefix = fullText.substring(0, schemeStart);
      const scheme = fullText.substring(schemeStart, schemeEnd);
      const separator = fullText.substring(schemeEnd, hostStart);
      const host = fullText.substring(hostStart, hostEnd);
      const path = fullText.substring(hostEnd);

      // Partition text into spans based on the computed `UrlDeemphasisMode`,
      // matching C++ `OmniboxView::UpdateTextStyle()`: all text gets the base
      // emphasis, then the scheme or host is re-emphasized depending on mode.
      const emphasizeBase = deemphasisMode === UrlDeemphasisMode.kNothing;
      const emphasizeScheme =
          emphasizeBase || deemphasisMode === UrlDeemphasisMode.kAllButScheme;
      const emphasizeHost =
          emphasizeBase || deemphasisMode === UrlDeemphasisMode.kAllButHost;

      createSpan(prefix, emphasizeBase);
      const schemeSpan = createSpan(scheme, emphasizeScheme);
      createSpan(separator, emphasizeBase);
      createSpan(host, emphasizeHost);
      createSpan(path, emphasizeBase);

      // Emphasize the scheme for security UI display purposes (if necessary),
      // matching `OmniboxView::UpdateTextStyle()` and
      // `OmniboxViewViews::UpdateSchemeStyle()`.
      if (schemeSpan && (schemeStrikeThrough || schemeDangerous)) {
        this.updateSchemeStyle_(
            schemeSpan, schemeStrikeThrough, schemeDangerous);
      }
    } else {
      // Normal search queries (non-URL text) render as a single undimmed span.
      createSpan(fullText, /*emphasize=*/ true);
    }

    // The ellipsis that elides overflowing text while the input is unfocused
    // (see searchbox_input.css) is painted in the #mirror's own color. Style it
    // like the trailing text, matching `gfx::RenderText::Elide()`. `fullText`
    // isn't empty, so there's always a trailing span.
    const lastSpan = textContainer.lastElementChild;
    assert(lastSpan);
    mirror.classList.toggle('dimmed', lastSpan.classList.contains('dimmed'));

    if (this.additionalText_) {
      const additionalTextSpan = document.createElement('span');
      additionalTextSpan.id = 'additionalText';
      additionalTextSpan.textContent = this.additionalText_;
      mirror.appendChild(additionalTextSpan);
    }

    // When an edit or `dir` change flips the focused input's computed
    // direction, Blink can leave `scrollLeft` at 0 (the start of the text),
    // leaving a caret at the end off-screen. Re-scroll while focused; leave
    // unfocused inputs at 0 for text-overflow ellipsis.
    const direction = getComputedStyle(input).direction;
    this.lastInputDirection_ = direction;
    if (direction !== prevDirection && !this.multiLineEnabled &&
        this.shadowRoot?.activeElement === input &&
        input.selectionStart === input.value.length &&
        input.selectionEnd === input.value.length) {
      this.scrollToEnd();
    } else {
      // Synchronize horizontal scroll position between <input> and #mirror for
      // long text.
      mirror.scrollLeft = input.scrollLeft;
    }
  }

  /**
   * Emphasizes the scheme component for security UI display purposes
   * (e.g. cert errors), matching OmniboxViewViews::UpdateSchemeStyle().
   */
  private updateSchemeStyle_(
      schemeSpan: HTMLElement, isStrikeThrough: boolean, isDangerous: boolean) {
    schemeSpan.classList.remove('dimmed');
    if (isStrikeThrough) {
      schemeSpan.classList.add('strikethrough');
    }
    if (isDangerous) {
      schemeSpan.classList.add('dangerous');
    }
  }

  protected onInputScroll_() {
    if (!this.urlEmphasisEnabled) {
      return;
    }
    const mirror = this.shadowRoot?.getElementById('mirror');
    if (mirror) {
      mirror.scrollLeft = this.inputElement.scrollLeft;
    }
  }

  private updateEllipsisState_() {
    if (!this.singleLineOnInlineAutocomplete) {
      this.showEllipsis_ = false;
      return;
    }

    const input =
        this.shadowRoot.querySelector<HTMLInputElement|HTMLTextAreaElement>(
            '#input');
    // Abort early if the searchbox input does not have focus or is missing.
    if (this.shadowRoot?.activeElement !== input || !input) {
      this.showEllipsis_ = false;
      return;
    }

    const hasInlineAutocomplete = this.lastInput_.inline !== '';
    // Verifies that the selection spans the entire autocompleted suffix
    // (from the end of user-typed text to the end of input), confirming
    // the user hasn't moved the cursor or edited the selection.
    const hasInlineSelection =
        input.selectionStart === this.lastInput_.text.length &&
        input.selectionEnd === input.value.length &&
        input.selectionStart !== input.selectionEnd;

    if (hasInlineAutocomplete && !hasInlineSelection) {
      this.setLastInput_({text: input.value, inline: ''});
      this.forceSingleLine_ = false;
    } else if (
        // If the user clicks into or moves the cursor within preview text,
        // exit forced single-line mode so they can edit normally.
        !hasInlineAutocomplete && this.forceSingleLine_ &&
        (input.selectionStart !== this.lastInput_.text.length ||
         input.selectionEnd !== this.lastInput_.text.length)) {
      this.forceSingleLine_ = false;
    }

    this.hasInlineSelection_ = hasInlineSelection;
    // Only force a reflow if the preconditions for showing the ellipsis are
    // met.
    this.showEllipsis_ =
        this.forceSingleLine_ && input.scrollWidth > input.clientWidth;
  }

  protected computePlaceholderText_(): string {
    if (this.inKeywordMode_()) {
      return this.inputKeywordModel?.placeholder || '';
    }
    return this.placeholderText ?? this.i18n('searchBoxHint');
  }

  protected computeDefaultIcon_(): string {
    if (this.inKeywordMode_()) {
      return this.inputKeywordModel?.iconPath ||
          '//resources/cr_components/searchbox/icons/search_cr23.svg';
    }
    return this.searchboxIcon;
  }

  protected inKeywordMode_(): boolean {
    return this.inputKeywordModel?.type === KeywordType.kInKeyword;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'cr-searchbox-input': SearchboxInputElement;
  }
}

customElements.define(SearchboxInputElement.is, SearchboxInputElement);
