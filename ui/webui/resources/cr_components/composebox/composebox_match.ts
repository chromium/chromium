// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';

import {computeSecondaryTextPlacement, createAutocompleteMatch} from '//resources/cr_components/search/autocomplete_match_utils.js';
import {formattedStringToHtml} from '//resources/cr_components/search/formatted_string.js';
import {assert, assertNotReachedCase} from '//resources/js/assert.js';
import {getUrlForCss, resolveSchemeRelativeUrl} from '//resources/js/icon.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import type {AutocompleteMatch, PageHandlerRemote as SearchboxPageHandlerRemote} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {ActionIconType, BadgeType, SecondaryTextPlacement, SuggestStyle} from '//resources/mojo/components/omnibox/browser/suggest_template_info.mojom-webui.js';
import {ToolMode} from '//resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';

import {computeImageUrl} from './common.js';
import {getCss} from './composebox_match.css.js';
import {getHtml} from './composebox_match.html.js';
import {ComposeboxProxyImpl} from './composebox_proxy.js';

export interface ComposeboxMatchElement {
  $: {
    iconContainer: HTMLElement,
    image: HTMLElement,
    remove: HTMLElement,
    textContainer: HTMLElement,
  };
}

export enum BaseLayout {
  TEXT = 'text',
  IMAGE = 'image',
}

function getEmptyHtml(): TrustedHTML {
  assert(window.trustedTypes);
  return window.trustedTypes.emptyHTML;
}

// Displays an autocomplete match
export class ComposeboxMatchElement extends CrLitElement {
  static get is() {
    return 'cr-composebox-match';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      //========================================================================
      // Public properties
      //========================================================================

      match: {type: Object},
      overrideClampLineNum: {
        type: Number,
        reflect: true,
      },

      /**
       * Index of the match in the autocomplete result. Used to inform embedder
       * of events such as deletion, click, etc.
       */
      matchIndex: {type: Number},

      resultSequenceId: {type: Number},

      toolMode: {
        type: Number,
        reflect: true,
      },

      removeButtonTitle_: {type: String},

      /** Rendered primary text based on autocomplete provided styling. */
      primaryTextHtml_: {type: String},

      /** Rendered secondary text based on autocomplete provided styling. */
      secondaryTextHtml_: {type: String},

      /** Separator between primary and inline secondary text. */
      separatorText_: {type: String},

      richImageSuggestionsEnabled: {type: Boolean},
      suggestStyle: {
        type: String,
        reflect: true,
      },
      baseLayout: {
        type: String,
        reflect: true,
      },

      /** Where the secondary text is rendered relative to the primary text. */
      secondaryTextPlacement: {
        type: String,
        reflect: true,
      },
      loading: {
        type: Boolean,
        reflect: true,
      },
    };
  }

  accessor loading: boolean = false;
  accessor match: AutocompleteMatch = createAutocompleteMatch();
  accessor overrideClampLineNum: number = -1;

  accessor matchIndex: number = -1;
  accessor resultSequenceId: number = 0;
  accessor toolMode: number = ToolMode.kUnspecified;
  accessor richImageSuggestionsEnabled: boolean = false;
  accessor suggestStyle: string = 'default';
  accessor baseLayout: BaseLayout = BaseLayout.TEXT;
  accessor secondaryTextPlacement: string = '';
  protected accessor removeButtonTitle_: string =
      loadTimeData.getString('removeSuggestion');
  protected accessor primaryTextHtml_: TrustedHTML = getEmptyHtml();
  protected accessor secondaryTextHtml_: TrustedHTML = getEmptyHtml();
  protected accessor separatorText_: string = '';

  private readonly searchboxHandler_: SearchboxPageHandlerRemote;
  private readonly isTopChromeSearchbox_: boolean =
      loadTimeData.getBoolean('isTopChromeSearchbox');

  constructor() {
    super();
    this.searchboxHandler_ = ComposeboxProxyImpl.getInstance().searchboxHandler;
    // Use mousedown to avoid clicks being swallowed by focusin.
    this.addEventListener('click', this.onMouseClick_.bind(this));
    this.addEventListener('focusin', this.onMatchFocusin_.bind(this));
    // Prevent default mousedown behavior (e.g., focus) to avoid layout shifts
    // that could interfere with click events, especially for ZPS suggestions.
    this.addEventListener('mousedown', this.onMousedown_.bind(this));
  }

  override connectedCallback() {
    super.connectedCallback();
    this.style.setProperty('--clamp-line-num', `${this.overrideClampLineNum}`);
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('match') ||
        changedProperties.has('richImageSuggestionsEnabled')) {
      this.suggestStyle = this.computeSuggestStyle_();
      this.baseLayout = this.computeBaseLayout_();
    }
    if (changedProperties.has('match')) {
      this.primaryTextHtml_ =
          formattedStringToHtml(this.match.suggestTemplate.primaryText);
      // Secondary text without a placement (e.g. "Google Search") stays hidden.
      this.secondaryTextPlacement =
          this.match.suggestTemplate.secondaryTextPlacement ===
              SecondaryTextPlacement.kUnspecified ?
          '' :
          computeSecondaryTextPlacement(this.match, this.isTopChromeSearchbox_);
      const secondaryText = this.secondaryTextPlacement &&
              this.match.suggestTemplate.secondaryText?.text ?
          this.match.suggestTemplate.secondaryText :
          null;
      this.secondaryTextHtml_ =
          secondaryText ? formattedStringToHtml(secondaryText) : getEmptyHtml();
      this.separatorText_ = secondaryText &&
              this.secondaryTextPlacement === 'in-front-of-primary-text' ?
          loadTimeData.getString('searchboxSeparator') :
          '';
    }
  }

  get isRichImage(): boolean {
    return this.suggestStyle === 'rich-image';
  }

  // Maps the backend SuggestStyle to a WebUI suggest-style string attribute.
  // When adding support for new SuggestStyle enum values (e.g. kEnriched,
  // kAnnotated), add a case here and define any variant-specific CSS overrides
  // in composebox_match.css.
  private computeSuggestStyle_(): string {
    switch (this.match.suggestTemplate.style) {
      case SuggestStyle.kRichImage:
        return (this.richImageSuggestionsEnabled &&
                Boolean(this.match.suggestTemplate.image?.url)) ?
            'rich-image' :
            'default';
      case SuggestStyle.kDefault:
      case SuggestStyle.kUnspecified:
      case SuggestStyle.kEnriched:
      case SuggestStyle.kAnnotated:
        return 'default';
      default:
        assertNotReachedCase(this.match.suggestTemplate.style);
    }
  }

  // Maps the current suggestion to its base layout category (TEXT vs IMAGE).
  // New text-based suggestions automatically inherit the shared text layout
  // (height, hover, selection, icons, and text clamping) from
  // base-layout="text".
  private computeBaseLayout_(): BaseLayout {
    switch (this.suggestStyle) {
      case 'rich-image':
        return BaseLayout.IMAGE;
      case 'default':
      default:
        return BaseLayout.TEXT;
    }
  }

  protected iconPath_(): string {
    return this.match.iconPath || '';
  }

  // Returns the class that styles the badge on the type icon, or an empty
  // string if there is no badge to show.
  protected getBadgeClass_(): string {
    switch (this.match.suggestTemplate.typeIconBadge) {
      case BadgeType.kDot:
        return 'dot';
      case BadgeType.kBadgeTypeUnspecified:
      case null:
        return '';
      default:
        assertNotReachedCase(this.match.suggestTemplate.typeIconBadge);
    }
  }

  // Returns the class that styles the action icon on the right side of the
  // match, or an empty string if there is none or desktop has no design for it.
  protected getActionIconClass_(): string {
    switch (this.match.suggestTemplate.actionIcon) {
      case ActionIconType.kDot:
        return 'dot';
      case ActionIconType.kActionIconTypeUnspecified:
      case ActionIconType.kQueryBuilding:
      case ActionIconType.kNavigationArrow:
      case null:
        return '';
      default:
        assertNotReachedCase(this.match.suggestTemplate.actionIcon);
    }
  }

  protected imageStyle_(): string {
    if (!this.isRichImage || this.loading) {
      return '';
    }
    const src = computeImageUrl(this.match.suggestTemplate.image?.url);
    return src ?
        `background-image: ${getUrlForCss(resolveSchemeRelativeUrl(src))};` :
        '';
  }

  private onMatchFocusin_() {
    if (this.loading) {
      return;
    }
    this.fire('match-focusin', {
      index: this.matchIndex,
    });
  }

  private onMousedown_(e: MouseEvent) {
    e.preventDefault();
  }

  private onMouseClick_(e: MouseEvent) {
    if (this.loading || e.button > 1) {
      // Only handle main (generally left) and middle button presses, and ignore
      // clicks while cards are in a loading state.
      return;
    }

    e.preventDefault();  // Prevents default browser action (navigation).

    const event = new CustomEvent('match-pre-accept', {
      bubbles: true,
      cancelable: true,
      composed: true,
      detail: {match: this.match},
    });
    this.dispatchEvent(event);
    if (event.defaultPrevented) {
      return;
    }

    this.searchboxHandler_.openAutocompleteMatch(
        this.resultSequenceId, this.matchIndex, this.match.destinationUrl,
        /*areMatchesShowing=*/ true,
        /*mouseButton=*/ e.button || 0, {
          altKey: e.altKey,
          ctrlKey: e.ctrlKey,
          metaKey: e.metaKey,
          shiftKey: e.shiftKey,
        },
        /*viaKeyboard=*/ false);

    this.fire('match-click', {
      ctrlKey: e.ctrlKey,
      metaKey: e.metaKey,
      shiftKey: e.shiftKey,
    });
  }

  protected onRemoveButtonClick_(e: MouseEvent) {
    if (e.button !== 0) {
      // Only handle main (generally left) button presses.
      return;
    }

    e.preventDefault();   // Prevents default browser action (navigation).
    e.stopPropagation();  // Prevents <iron-selector> from selecting the match.

    this.searchboxHandler_.deleteAutocompleteMatch(
        this.matchIndex, this.match.destinationUrl);
  }

  protected onRemoveButtonMousedown_(e: Event) {
    e.preventDefault();  // Prevents default browser action (focus).
  }

  isRemoveButtonFocused(): boolean {
    return this.shadowRoot.activeElement === this.$.remove;
  }

  /**
   * Returns whether pressing Tab (or Shift-Tab when `shiftKey` is true) while
   * this match is active will move focus outside of this match element rather
   * than between internal focusable controls (such as the remove button).
   */
  willTabExitMatch(shiftKey: boolean = false): boolean {
    return shiftKey ?
        !this.isRemoveButtonFocused() :
        (!this.match.supportsDeletion || this.isRemoveButtonFocused());
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'cr-composebox-match': ComposeboxMatchElement;
  }
}

customElements.define(ComposeboxMatchElement.is, ComposeboxMatchElement);
