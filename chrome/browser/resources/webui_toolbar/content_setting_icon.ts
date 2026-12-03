// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './toolbar_chip_button.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import '/shared/icons.js';

import {assertNotReachedCase} from '//resources/js/assert.js';
import {TrackedElementManager} from '//resources/js/tracked_element/tracked_element_manager.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import {AnimationTracker} from '/shared/animation_tracker.js';
import {isMacContextClick} from '/shared/toolbar_button.js';
import type {ContentSettingImageState} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';
import {ContentSettingImageType} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';

import {BrowserProxyImpl} from './browser_proxy.js';
import type {BrowserProxy} from './browser_proxy.js';
import {getCss} from './content_setting_icon.css.js';
import {getHtml} from './content_setting_icon.html.js';
import {ToolbarActionMixin} from './toolbar_action_mixin.js';
import type {ToolbarChipButtonElement} from './toolbar_chip_button.js';

// Duration (in ms) for the fade/slide animation of the chip label, matching
// kIconLabelFadeAnimationDurationMs in views::IconLabelBubbleView and
// --toolbar-chip-expand-duration in CSS.
const FADE_ANIMATION_DURATION_MS = 600;

// Duration (in ms) to hold the label visible before collapsing after a bubble
// closes or pointer interaction finishes, matching SetUpForInOutAnimation() in
// views::IconLabelBubbleView.
const COLLAPSE_HOLD_DURATION_MS = 1800;

// Delay (in ms) before the label automatically begins collapsing when running
// the in-out animation (appearance of label: 600ms + statically showing label:
// 1800ms).
const AUTO_COLLAPSE_DELAY_MS =
    FADE_ANIMATION_DURATION_MS + COLLAPSE_HOLD_DURATION_MS;

// Total duration (in ms) to statically display the label before auto-collapsing
// when prefers-reduced-motion is active. Matches the full slide animation
// duration in views::IconLabelBubbleView::SetUpForInOutAnimation().
const REDUCED_MOTION_AUTO_COLLAPSE_DELAY_MS =
    2 * FADE_ANIMATION_DURATION_MS + COLLAPSE_HOLD_DURATION_MS;

export interface ContentSettingIconElement {
  $: {
    chip: ToolbarChipButtonElement,
    label: HTMLElement,
  };
}

const initialState: ContentSettingImageState = {
  type: ContentSettingImageType.kCookies,
  isBlocked: false,
  tooltip: '',
  accessibilityString: '',
  shouldRunAnimation: false,
  shouldKeepLabelExpanded: false,
  explanatoryString: '',
  identifier: {
    nativeIdentifier: '',
    secondaryIdentifier: '',
  },
};

const ContentSettingIconElementBase =
    ToolbarActionMixin(CrLitElement, initialState);

export class ContentSettingIconElement extends ContentSettingIconElementBase {
  static get is() {
    return 'content-setting-icon';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      shouldShowLabel_: {
        type: Boolean,
        reflect: true,
        attribute: 'should-show-label',
      },
      suppressTransitions_: {
        type: Boolean,
      },
      buttonTabIndex: {type: Number},
    };
  }

  protected accessor shouldShowLabel_: boolean = false;

  // Used to instantly neutralize CSS transitions when snapping the chip to its
  // fully expanded state when the bubble opens so the chip shows its full,
  // unclipped label rather than freezing partially expanded.
  protected accessor suppressTransitions_: boolean = false;

  accessor buttonTabIndex: number = 0;

  private browserProxy_: BrowserProxy = BrowserProxyImpl.getInstance();
  private collapseTimerId_: number|null = null;
  private expandTimerId_: number|null = null;
  // Whether the label is currently being kept expanded until the user has
  // opened and closed the bubble (see `shouldKeepLabelExpanded`).
  private keepLabelExpanded_: boolean = false;

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.clearExpandTimer_();
    this.clearCollapseTimer_();
    this.keepLabelExpanded_ = false;
    this.shouldShowLabel_ = false;
    this.suppressTransitions_ = false;
  }

  override getElementId(state: ContentSettingImageState): string|undefined {
    return state.identifier?.nativeIdentifier || undefined;
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('state')) {
      this.handleAnimationTrigger_(changedProperties.get('state'));
    }

    if (changedProperties.has('trackedHighlighted')) {
      this.handleBubbleVisibilityChanged_(
          changedProperties.get('trackedHighlighted'));
    }
  }

  /**
   * Processes new incoming state from C++ to determine if the CSS expansion
   * animation should be triggered.
   */
  private handleAnimationTrigger_(oldState?: ContentSettingImageState) {
    const isNewAnimationRequest = this.state.shouldRunAnimation &&
        this.state.explanatoryString &&
        (!oldState || !oldState.shouldRunAnimation);

    // Collapse a label that was kept expanded (without animating) if it is
    // about to be re-animated, or if it should no longer be kept expanded.
    if (this.keepLabelExpanded_ &&
        (isNewAnimationRequest || !this.state.shouldKeepLabelExpanded)) {
      this.clearExpandTimer_();
      this.keepLabelExpanded_ = false;
      this.suppressTransitions_ = true;
      this.shouldShowLabel_ = false;
    }

    // Start the animation when C++ tells us to (and there is an explanatory
    // label string to show, matching Native Views `if (string_id)`), but only
    // if it's a new request (to ignore spurious identical backend state
    // updates).
    if (isNewAnimationRequest) {
      this.keepLabelExpanded_ = this.state.shouldKeepLabelExpanded;
      this.clearCollapseTimer_();
      this.clearExpandTimer_();

      // Defer setting `shouldShowLabel_` until after the element has initially
      // rendered without it. This ensures the browser has a layout to
      // transition FROM, allowing CSS keyframes/transitions to fire.
      this.expandTimerId_ = setTimeout(() => {
        this.expandTimerId_ = null;
        if (!this.isConnected) {
          // Bail out if the element was detached from the DOM during the
          // async tick (e.g. tab closed or navigated away). It won't be
          // reattached, so we don't need to try and schedule timers for it.
          return;
        }
        // Force a synchronous style/layout calculation (reflow) so the browser
        // commits the initial collapsed (`max-width: 0`) style before
        // `shouldShowLabel_ = true` updates it (`setTimeout(0)` can fire before
        // the next animation frame's style pass).
        this.$.label.getBoundingClientRect();
        // Enable CSS transitions so the expansion physically animates (unless
        // the bubble is currently open, in which case snap fully open).
        this.suppressTransitions_ = this.trackedHighlighted;
        this.shouldShowLabel_ = true;
        if (!this.keepLabelExpanded_ && !this.trackedHighlighted) {
          this.startCollapseTimer_();
        }
      }, 0);
    }
  }

  /**
   * Locks the expansion layout statically if the bubble is actively open, or
   * resumes the collapse sequence if the bubble is dismissed.
   */
  private handleBubbleVisibilityChanged_(oldTrackedHighlighted?: boolean) {
    // When the bubble is opened, pause collapse and snap the chip fully open so
    // it shows the complete, unclipped label while highlighted. When closed,
    // resume smooth transitions and collapse after a hold delay.
    if (this.trackedHighlighted) {
      this.clearCollapseTimer_();
      this.suppressTransitions_ = true;
      if (this.isLabelVisibleOrAnimating_()) {
        this.shouldShowLabel_ = true;
      }
    } else if (oldTrackedHighlighted) {
      this.suppressTransitions_ = false;
      if (this.keepLabelExpanded_) {
        // Now that the bubble is closed, collapse the label again.
        this.clearExpandTimer_();
        this.keepLabelExpanded_ = false;
        this.shouldShowLabel_ = false;
      } else if (this.shouldShowLabel_) {
        this.startCollapseTimer_(COLLAPSE_HOLD_DURATION_MS);
      }
    }
  }

  protected getTooltip_(): string {
    return this.adjustTooltipForHelpBubble(this.state.tooltip);
  }

  override focus() {
    this.$.chip.focus();
  }

  protected getIconName_(): string {
    const iconType = this.state.type;
    const blocked = this.state.isBlocked;
    let iconName = '';

    switch (iconType) {
      case ContentSettingImageType.kCookies:
        iconName = blocked ? 'database_off' : 'database';
        break;
      case ContentSettingImageType.kImages:
        iconName = blocked ? 'hide_image' : 'photo';
        break;
      case ContentSettingImageType.kJavaScript:
        iconName = blocked ? 'code_off' : 'code_24';
        break;
      case ContentSettingImageType.kMixedScript:
        iconName = blocked ? 'warning_off' : 'warning';
        break;
      case ContentSettingImageType.kSound:
        iconName = blocked ? 'volume_off' : 'volume_up';
        break;
      case ContentSettingImageType.kAds:
        iconName = blocked ? 'ad_off' : 'ad';
        break;
      case ContentSettingImageType.kGeolocation:
        iconName = blocked ? 'location_off' : 'location_on';
        break;
      case ContentSettingImageType.kProtocolHandlers:
        iconName = blocked ? 'protocol_handler_off' : 'protocol_handler';
        break;
      case ContentSettingImageType.kMidiSysex:
        iconName = blocked ? 'piano_off' : 'piano';
        break;
      case ContentSettingImageType.kAutomaticDownloads:
        iconName = blocked ? 'file_download_off' : 'download_20';
        break;
      case ContentSettingImageType.kClipboardReadWrite:
        iconName = blocked ? 'content_paste_off' : 'content_paste';
        break;
      case ContentSettingImageType.kMediaStream:
        iconName = blocked ? 'videocam_off' : 'videocam';
        break;
      case ContentSettingImageType.kNotifications:
        iconName = blocked ? 'notifications_off' : 'notifications';
        break;
      case ContentSettingImageType.kSensors:
        iconName = blocked ? 'sensors_off' : 'sensors';
        break;
      case ContentSettingImageType.kStorageAccess:
        iconName = blocked ? 'vr180_create2d_off' : 'vr180_create2d';
        break;
      case ContentSettingImageType.kPopups:
        iconName = blocked ? 'iframe_off' : 'iframe';
        break;
      case ContentSettingImageType.kFramebust:
        iconName = blocked ? 'open_in_new_off' : 'open_in_new_20';
        break;
      // <if expr="enable_smart_card">
      case ContentSettingImageType.kSmartCard:
        // Indicator shows only when at least one connection is active, hence no
        // need for the off icon.
        iconName = 'smart_card_reader';
        break;
      // </if>
      // <if expr="is_win">
      case ContentSettingImageType.kProtectedMediaIdentifier:
        iconName = blocked ? 'sync_saved_locally_off' : 'sync_saved_locally';
        break;
      // </if>
      default:
        assertNotReachedCase(iconType);
    }
    return iconName ? `webui-toolbar-shared:${iconName}` : '';
  }

  protected getAriaLabel_(): string {
    return this.state.accessibilityString || this.state.tooltip;
  }

  private showContentSettingsBubble_(e: PointerEvent) {
    TrackedElementManager.getInstance().notifyElementActivated(this);
    // Keyboard synthetic clicks generate PointerEvents with an empty
    // pointerType in WebUI, whereas natural pointer clicks have a valid
    // pointerType (e.g., 'mouse', 'touch', 'pen').
    const isPointerInteraction = !!e.pointerType;
    this.browserProxy_.toolbarUIHandler.showContentSettingsBubble(
        this.state.type, isPointerInteraction);
  }

  private clearExpandTimer_() {
    if (this.expandTimerId_ !== null) {
      clearTimeout(this.expandTimerId_);
      this.expandTimerId_ = null;
    }
  }

  private clearCollapseTimer_() {
    if (this.collapseTimerId_ !== null) {
      clearTimeout(this.collapseTimerId_);
      this.collapseTimerId_ = null;
    }
  }

  private startCollapseTimer_(delayMs?: number) {
    this.clearCollapseTimer_();
    this.suppressTransitions_ = false;

    if (delayMs === undefined) {
      delayMs = AnimationTracker.showAnimations ?
          AUTO_COLLAPSE_DELAY_MS :
          REDUCED_MOTION_AUTO_COLLAPSE_DELAY_MS;
    }

    this.collapseTimerId_ = setTimeout(() => {
      this.collapseTimerId_ = null;
      this.shouldShowLabel_ = false;
    }, delayMs);
  }

  private isLabelVisibleOrAnimating_(): boolean {
    return this.shouldShowLabel_ || this.collapseTimerId_ !== null ||
        this.$.label.getAnimations().length > 0;
  }

  protected onClick_(e: PointerEvent) {
    this.showContentSettingsBubble_(e);
  }

  protected onAuxclick_(e: PointerEvent) {
    // Handles both middle and right clicks.
    this.showContentSettingsBubble_(e);
  }

  protected onContextmenu_(e: PointerEvent) {
    // Prevent the default browser context menu on right click. The right click
    // action is natively handled as opening the bubble on release, which we
    // process in onAuxclick_ (or onPointerup_ for Mac Ctrl+LeftClick) instead
    // to avoid double-triggering.
    e.preventDefault();
  }

  protected onPointerdown_() {
    if (this.isLabelVisibleOrAnimating_()) {
      // If the user presses down on the chip while it is animating (either
      // expanding or collapsing), cancel the collapse timer and keep
      // `shouldShowLabel_ = true` so the chip expands to its full width and
      // does not collapse while the pointer is held down.
      // Note: If the user presses down on the chip, drags the pointer outside
      // the chip, and releases without opening the bubble, `onPointerup_` will
      // not fire on the chip and the label will remain expanded, matching
      // Native Views (`ContentSettingImageView::OnMousePressed`).
      this.clearCollapseTimer_();
      this.shouldShowLabel_ = true;
    }

    this.browserProxy_.toolbarUIHandler.onContentSettingImagePointerDown(
        this.state.type);
  }

  protected onPointerup_(e: PointerEvent) {
    if (!this.trackedHighlighted && !this.keepLabelExpanded_ &&
        this.shouldShowLabel_) {
      this.startCollapseTimer_(COLLAPSE_HOLD_DURATION_MS);
    }

    // On Mac, Blink suppresses both 'click' and 'auxclick' for Ctrl+LeftClick,
    // so handle it here on release to match native views.
    if (isMacContextClick(e)) {
      this.showContentSettingsBubble_(e);
    }
  }

  protected onPointerenter_() {
    this.fire('chip-pointerenter');
  }

  protected onPointerleave_() {
    this.fire('chip-pointerleave');
  }

  protected onPointercancel_() {
    if (!this.trackedHighlighted && !this.keepLabelExpanded_ &&
        this.shouldShowLabel_) {
      this.startCollapseTimer_(COLLAPSE_HOLD_DURATION_MS);
    }
    this.fire('chip-pointercancel');
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'content-setting-icon': ContentSettingIconElement;
  }
}

customElements.define(ContentSettingIconElement.is, ContentSettingIconElement);
