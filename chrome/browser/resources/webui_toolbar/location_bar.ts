// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './readonly_omnibox.js';
import './location_icon.js';
import './content_settings_icons.js';
import './page_action_icons.js';
import './selected_keyword.js';
import '/shared/permission_dashboard.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';

import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement, nothing} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {PressHandler} from '/shared/toolbar_button.js';
import type {OverflowMenuItem} from '/shared/toolbar_ui_api.mojom-webui.js';
import {FocusRequestTarget, LocationBarFocusWithin, PageActionId} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';
import type {LocationBarState} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';

import type {ToolbarAppElement} from './app.js';
import {BrowserProxyImpl, createDefaultLocationBarState, INVALID_FOCUS_REQUEST_HANDLE} from './browser_proxy.js';
import type {BrowserProxy, FocusRequestHandle} from './browser_proxy.js';
import {getCss} from './location_bar.css.js';
import {getHtml} from './location_bar.html.js';
import type {PageActionIconsElement} from './page_action_icons.js';
import type {ReadonlyOmniboxElement} from './readonly_omnibox.js';
import type {ResponsiveControl} from './responsive_control.js';

export interface LocationBarElement {
  $: {
    omnibox: ReadonlyOmniboxElement,
    pageActions: PageActionIconsElement,
  };
}

export class LocationBarElement extends CrLitElement implements
    ResponsiveControl {
  // The smallest allowed width of the location bar. Going below this value
  // would not leave enough room for basic indicators, e.g. permissions
  // request chips. This must be below the C++ browser-side value returned by
  // WebUILocationBar::MinimumSize() to allow all controls to be force shown
  // after the window has been adjusted to its minimum width.
  static readonly LOCATION_BAR_MIN_WIDTH = 120;
  // The preferred width of the location bar. It will, based on priority order,
  // try to assume this width when ResponsiveControls are all being sized. At
  // the end of that process, expandUpToPreferredWidth() will be invoked, and it
  // will claim any extra available width. These values match the preferred
  // width of LocationBarView on each platform, and must match
  // WebUILocationBar::PreferredSize() in
  // chrome/browser/ui/views/location_bar/webui_location_bar.cc.
  // <if expr="is_win">
  static readonly LOCATION_BAR_PREFERRED_WIDTH = 258;
  // </if>
  // <if expr="is_macosx">
  static readonly LOCATION_BAR_PREFERRED_WIDTH = 292;
  // </if>
  // <if expr="is_linux">
  static readonly LOCATION_BAR_PREFERRED_WIDTH = 358;
  // </if>
  // <if expr="is_chromeos">
  static readonly LOCATION_BAR_PREFERRED_WIDTH = 284;
  // </if>

  static get is() {
    return 'location-bar';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    if (this.waitForState && !this.contentRendered_) {
      return nothing;
    }
    this.contentRendered_ = true;
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      locationBarState: {type: Object},
      isPopupOpen: {type: Boolean},
      touchUi: {type: Boolean},
      waitForState: {type: Boolean},
      chipsKeyboardNavigable: {type: Boolean},
    };
  }

  accessor locationBarState: LocationBarState = createDefaultLocationBarState();

  accessor isPopupOpen: boolean = false;
  accessor touchUi: boolean = false;
  // While true and the contents have not rendered yet, render() returns
  // nothing. toolbar-app binds this to "no ToolbarState received yet", so it is
  // true from toolbar-app's first render until the browser's first
  // ToolbarState arrives, and again after toolbar-app is disconnected. The
  // contents then render once, from real state, instead of first from
  // createDefaultLocationBarState(). Once rendered they stay, so a reconnected
  // toolbar keeps showing the last state.
  //
  // This does not delay the first frame. The host element still renders, and
  // this element's update completes synchronously, so toolbar-app reports the
  // page as initialized at the same time as before. A frame painted before the
  // state arrives shows the empty location bar.
  accessor waitForState: boolean = false;

  accessor chipsKeyboardNavigable: boolean = true;

  private browserProxy_: BrowserProxy = BrowserProxyImpl.getInstance();
  private focusWithin_: LocationBarFocusWithin = LocationBarFocusWithin.kNone;
  private contentRendered_: boolean = false;
  private onWindowFocus_ = () => this.updateFocusWithin_(/*forceNotify=*/ true);
  private focusRequestHandle_: FocusRequestHandle =
      INVALID_FOCUS_REQUEST_HANDLE;

  override connectedCallback() {
    super.connectedCallback();
    // Need to use focusin/focusout and not focus/blur here since we
    // specifically want the events from child elements. Listen on the shadow
    // root to also see focus moving between its elements, e.g. from a
    // permission chip to the omnibox.
    this.shadowRoot.addEventListener('focusin', this.onFocusin_.bind(this));
    this.shadowRoot.addEventListener('focusout', this.onFocusout_.bind(this));
    // Blink suppresses focusin/focusout while the document is unfocused and
    // dispatches window focus on regain. Re-check DOM focus then so a focus
    // move while unfocused is still reported.
    window.addEventListener('focus', this.onWindowFocus_);
    this.focusRequestHandle_ = this.browserProxy_.addFocusRequestListener(
        this.onFocusRequest_.bind(this));
  }

  override disconnectedCallback() {
    window.removeEventListener('focus', this.onWindowFocus_);
    this.browserProxy_.removeFocusRequestListener(this.focusRequestHandle_);
    this.focusRequestHandle_ = INVALID_FOCUS_REQUEST_HANDLE;
    super.disconnectedCallback();
  }

  // Handles focus requests for the permission chips, e.g. from pane traversal.
  private onFocusRequest_(target: FocusRequestTarget) {
    if (target === FocusRequestTarget.kPermissionChips) {
      this.shadowRoot.querySelector('permission-dashboard')?.focusChips();
      // The browser assumes that a chip takes focus, so report the result even
      // if it didn't change.
      this.notifyFocusWithin_(this.getFocusWithin_());
    }
  }

  override willUpdate(changedProperties: PropertyValues<this>): void {
    super.willUpdate(changedProperties);
    if (changedProperties.has('locationBarState')) {
      this.isPopupOpen = this.locationBarState.locationBarFlags.popupOpen;
    }
  }

  override updated(changedProperties: PropertyValues<this>): void {
    super.updated(changedProperties);
    if (changedProperties.has('locationBarState') ||
        changedProperties.has('waitForState')) {
      // Until the contents render, locationBarState is the placeholder from
      // createDefaultLocationBarState(), so leave the host classes alone.
      if (!this.contentRendered_) {
        return;
      }
      this.classList.toggle(
          'popup-open', this.locationBarState.locationBarFlags.popupOpen);
      this.classList.toggle(
          'input-in-progress',
          this.locationBarState.locationBarFlags.userInputInProgress);
      this.classList.toggle(
          'no-focus-ring',
          this.locationBarState.locationBarFlags.popupOpen ||
              this.locationBarState.locationBarFlags.forceAimButtonFocusRing);
      const pageActions = this.locationBarState.pageActionStates;
      const isAimLastVisible = pageActions && pageActions.length === 1 &&
          pageActions[0]?.pageActionId === PageActionId.kActionAiMode;
      this.classList.toggle('aim-last-page-action', isAimLastVisible);

      const aimButton = this.$.pageActions.aiModePageAction();
      if (aimButton) {
        aimButton.forceFocusRing =
            this.locationBarState.locationBarFlags.forceAimButtonFocusRing;
      }
    }
  }

  protected onChipPointerenter_() {
    this.toggleAttribute('chip-hovered', true);
  }

  protected onChipPointerleave_() {
    this.toggleAttribute('chip-hovered', false);
  }

  protected onChipPointercancel_() {
    this.onChipPointerleave_();
  }

  private onFocusin_() {
    this.updateFocusWithin_();
  }

  private onFocusout_(e: Event) {
    // If focus moves to another element in the location bar, focusin follows
    // and reports it. `activeElement` is already cleared here, so updating now
    // would report kNone in between.
    const relatedTarget = (e as FocusEvent).relatedTarget;
    if (relatedTarget instanceof Node &&
        this.shadowRoot.contains(relatedTarget)) {
      return;
    }
    this.updateFocusWithin_();
  }

  /**
   * Calculates the maximum width of the location bar's content area, taking
   * into account the current size of all other controls on the toolbar and the
   * width of the window. Note that this is available width in a CSS sense, so,
   * e.g., exterior margins are not included in the return value. Requires the
   * location bar be displayed to accurately calculate this value.
   *
   * To achieve this without replicating CSS layout calculations (margins,
   * padding, gaps, child visibility, walking through children), it adds the
   * `ToolbarAppElement.getAvailableWidth()` to current width of the location
   * bar.
   *
   * Always returns a value of at least LOCATION_BAR_MIN_WIDTH, even if there's
   * not that much width available.
   */
  private getMaxAvailableWidth(): number {
    const shadowRoot = this.getRootNode() as ShadowRoot;
    if (!shadowRoot || !shadowRoot.host) {
      return 0;
    }
    const toolbarApp = shadowRoot.host as ToolbarAppElement;
    // Use `getBoundingClientRect().width` to get the exact fractional width
    // rather than the rounded `clientWidth`, to match getAvailableWidth(). With
    // `box-sizing: border-box` and no border, this is the same as the value
    // `style.width` is set to.
    const availableWidth =
        toolbarApp.getAvailableWidth() + this.getBoundingClientRect().width;
    // Always consider at least the minimum required width available.
    return Math.max(availableWidth, LocationBarElement.LOCATION_BAR_MIN_WIDTH);
  }

  // ResponsiveControl implementation
  shouldBeShown(): boolean {
    return true;
  }

  setToMinWidth() {
    this.style.width = `${LocationBarElement.LOCATION_BAR_MIN_WIDTH}px`;
  }

  setToPreferredWidth() {
    this.style.width = `${LocationBarElement.LOCATION_BAR_PREFERRED_WIDTH}px`;
  }

  // For the location bar, the "preferred width" is maximum width the location
  // bar will assume before space is allocated to lower priority
  // ResponsiveControls. At the end of layout, any remaining available space is
  // allocated to the location bar by calling setToMaxAvailableWidth(),
  // potentially increasing its size beyond its preferred width.
  expandUpToPreferredWidth() {
    const width = Math.min(
        this.getMaxAvailableWidth(),
        LocationBarElement.LOCATION_BAR_PREFERRED_WIDTH);
    this.style.width = `${width}px`;
  }

  controlsToAddToOverflowMenu(): OverflowMenuItem[] {
    return [];
  }

  // Sets the width to include all remaining unclaimed space on the toolbar.
  // Will not set to less than minimum width.
  //
  // TODO(crbug.com/491791965): Should we shrink the location bar to even less
  // than the minimum if there's less width than that available?
  setToMaxAvailableWidth() {
    this.style.width = `${this.getMaxAvailableWidth()}px`;
  }

  private updateFocusWithin_(forceNotify: boolean = false) {
    // Track only DOM focus within this shadow root; the browser side combines
    // this with Views focus on the toolbar WebView, avoiding stale async Mojo
    // blurs when the document loses focus. Force-notify on `window` focus
    // because C++ does not immediately restore `focus_within_` on all toolbar
    // WebView focus gains (such as mouse clicks or keyboard traversal that may
    // target another control), so we must re-send the current value if DOM
    // focus was already inside `<location-bar>`.
    const focusWithin = this.getFocusWithin_();
    if (focusWithin !== this.focusWithin_ ||
        (forceNotify && focusWithin !== LocationBarFocusWithin.kNone)) {
      this.notifyFocusWithin_(focusWithin);
    }
  }

  // Returns what has DOM focus inside this shadow root, if anything. The
  // browser uses whether a permission chip has focus for pane traversal.
  private getFocusWithin_(): LocationBarFocusWithin {
    const activeElement = this.shadowRoot.activeElement;
    if (!activeElement) {
      return LocationBarFocusWithin.kNone;
    }
    return activeElement.localName === 'permission-dashboard' ?
        LocationBarFocusWithin.kPermissionChips :
        LocationBarFocusWithin.kOther;
  }

  private notifyFocusWithin_(focusWithin: LocationBarFocusWithin) {
    this.focusWithin_ = focusWithin;
    this.browserProxy_.toolbarUIHandler.onLocationBarFocusWithinChanged(
        focusWithin);
  }

  protected getClearButtonTitle_(): string {
    return loadTimeData.getString('clearButtonTooltip');
  }

  protected getClearButtonIcon_(): string {
    return this.touchUi ? 'webui-toolbar:backspace_filled' :
                          'webui-toolbar:close';
  }

  protected shouldShowClearButton_(): boolean {
    return this.locationBarState.locationBarFlags.userInputInProgress &&
        this.locationBarState.omniboxViewState.textPieces.some(
            piece => piece.text.length > 0) &&
        this.locationBarState.locationBarFlags.isVirtualKeyboardVisible;
  }

  protected clearPressHandler_: PressHandler = new PressHandler(
      /*onLongPress=*/ () => {},
      /*onShortPress=*/ () => this.clearInput_(),
      /*canLongPress=*/ () => false,
  );

  private clearInput_() {
    this.$.omnibox.clearInput();
  }

  protected onClearClick_(e: MouseEvent) {
    // Only keyboard `click` (Enter/Space) are handled here, which triggers a
    // left-click equivalent. Keyboard 'click' has detail === 0.
    if (e.detail === 0) {
      this.clearInput_();
    }
  }

  protected isPermissionDashboardVisible_(): boolean {
    const dashboard = this.locationBarState.lhsChipsState.permissionDashboard;
    return dashboard.indicatorChip.isVisible || dashboard.requestChip.isVisible;
  }

  protected chipTabIndex_(): number {
    return this.chipsKeyboardNavigable ? 0 : -1;
  }

  protected permissionBubblesKeyboardNavigable_(): boolean {
    // <if expr="not is_macosx">
    return true;
    // </if>

    // <if expr="is_macosx">
    // On Mac, permission bubbles can only be tabbed to if keyboard navigation
    // is on.
    return this.chipsKeyboardNavigable;
    // </if>
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'location-bar': LocationBarElement;
  }
}

customElements.define(LocationBarElement.is, LocationBarElement);
