// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_components/composebox/threads_rail.js';
import './lhs_brandmark.js';
import './lhs_error_view.js';
import './lhs_ghost_loader.js';

import {COLOR_PROVIDER_CHANGED, ColorChangeUpdater} from 'chrome://resources/cr_components/color_change_listener/colors_css_updater.js';
import type {ThreadsRailElement} from 'chrome://resources/cr_components/composebox/threads_rail.js';
import {LhsClientAction} from 'chrome://resources/cr_components/composebox/threads_rail.js';
import type {LhsRailConfig} from 'chrome://resources/cr_components/composebox/threads_rail.js';
import {assert, assertNotReachedCase} from 'chrome://resources/js/assert.js';
import {EventTracker} from 'chrome://resources/js/event_tracker.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from './i18n_setup.js';
import type {IframeElement} from './iframe.js';
import {getCss} from './left_hand_side.css.js';
import {getHtml} from './left_hand_side.html.js';
import type {LhsBrandmarkElement} from './lhs_brandmark.js';
import {recordBoolean, recordDuration, recordEnumeration, recordThreadsRailExpandedAction, ThreadsRailExpandedAction} from './metrics_utils.js';
import type {Doodle} from './new_tab_page.mojom-webui.js';
import {WindowProxy} from './window_proxy.js';

const DEFAULT_EXPANDED_LHS_WIDTH_PX = 261;
// Matches Search's `ATVM_OPEN_WITH_FADE_IN_VALUE` (set when
// `AimLhs.enable_ntp_lhs_to_aim_fade_transition` is enabled).
const ATVM_OPEN_WITH_FADE_IN_VALUE = '4';
// Duration of the outgoing `atvm=4` fade-out transition in milliseconds. Keep
// in sync with the `is-navigating_` transition in left_hand_side.css.
const NAVIGATE_FADE_OUT_DURATION_MS = 300;

// Check `sourceCapabilities` rather than `detail === 0` since Blink sets
// `detail = 1` on accessibility actions (`kFromAccessibility`).
function isNonPointerClick(e: MouseEvent): boolean {
  return e.sourceCapabilities === null;
}

// LINT.IfChange(NTPThreadsRailLoadError)
/**
 * Why the expanded LHS error view was shown. This enum must match the
 * numbering for NTPThreadsRailLoadError in enums.xml. These values are
 * persisted to logs. Entries should not be renumbered, removed or reused.
 */
export enum ThreadsRailLoadError {
  // The browser was offline when the rail was expanded.
  OFFLINE = 0,
  // The expanded iframe did not post NTP_LHS_READY within
  // threadsRailLoadTimeoutMs_ of the ghost loader being shown.
  TIMEOUT = 1,
  MAX_VALUE = TIMEOUT,
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/new_tab_page/enums.xml:NTPThreadsRailLoadError)
type NtpLhsThemeKey = keyof NtpLhsThemePalette;

interface NtpLhsSetThemeMessage {
  type: NtpLhsMessageType.NTP_LHS_SET_THEME;
  theme: NtpLhsThemePalette;
  isDark?: boolean;
  iconSize?: number;
}

type ChromeToSearchLhsMessage =
    NtpLhsSetThemeMessage|{type: NtpLhsMessageType.NTP_LHS_FOCUS};

// Maps each `NtpLhsThemePalette` key to its corresponding
// `--color-new-tab-page-threads-rail-<suffix>` CSS variable from
// `chrome_color_id.h`.
const NTP_LHS_THEME_CSS_VARS: Record<NtpLhsThemeKey, string> = {
  'primaryFont': 'primary-font',
  'secondaryFont': 'secondary-font',
  'railBackground': 'background',
  'flyoutMenuBackground': 'flyout-menu-background',
  'surfaceContainer': 'surface-container',
  'surfaceContainerHigh': 'surface-container-high',
  'surfaceContainerHighest': 'surface-container-highest',
  'primary': 'primary',
  'tooltipContainer': 'tooltip-container',
  'hoverBackgroundColor': 'hover-background',
  'selectedBackgroundColor': 'selected-background',
  'loaderBaseColor': 'loader-base',
  'loaderHighlightColor': 'loader-highlight',
  'brandPrimaryFont': 'brand-primary-font',
  'brandSecondaryFont': 'brand-secondary-font',
  'menuOpenBackgroundColor': 'menu-open-background',
  'containerBackground': 'container-background',
  'dividerColor': 'divider',
  'scrimColor': 'scrim',
  'scrollbarThumbColor': 'scrollbar-thumb',
  'updateDotColor': 'update-dot',
};

export enum NtpLhsMessageType {
  NTP_LHS_READY = 'NTP_LHS_READY',
  NTP_LHS_CLOSE = 'NTP_LHS_CLOSE',
  NTP_LHS_NEW_THREAD = 'NTP_LHS_NEW_THREAD',
  NTP_LHS_NAVIGATE = 'NTP_LHS_NAVIGATE',
  NTP_LHS_SET_THEME = 'NTP_LHS_SET_THEME',
  NTP_LHS_FOCUS = 'NTP_LHS_FOCUS',
}

export interface NtpLhsReadyMessage {
  type: NtpLhsMessageType.NTP_LHS_READY;
  width?: number;
}

export interface NtpLhsCloseMessage {
  type: NtpLhsMessageType.NTP_LHS_CLOSE;
  // Whether the close action was triggered via keyboard or accessibility (true)
  // rather than a pointer click (false). When omitted (older Search builds),
  // Chrome falls back to the expand input modality.
  focusVisible?: boolean;
}

export interface NtpLhsNewThreadMessage {
  type: NtpLhsMessageType.NTP_LHS_NEW_THREAD;
}

export interface NtpLhsNavigateMessage {
  type: NtpLhsMessageType.NTP_LHS_NAVIGATE;
  url: string;
}

export type SearchToChromeLhsMessage = NtpLhsReadyMessage|NtpLhsCloseMessage|
    NtpLhsNewThreadMessage|NtpLhsNavigateMessage;

/**
 * Theme palette forwarded to the embedded Search AI Mode LHS iframe via
 * `NTP_LHS_SET_THEME`. Property names must stay in sync with Search's
 * `NtpLhsThemePalette` (`ntp_lhs_post_message.ts`).
 */
export interface NtpLhsThemePalette {
  primaryFont?: string;
  secondaryFont?: string;
  railBackground?: string;
  flyoutMenuBackground?: string;
  surfaceContainer?: string;
  surfaceContainerHigh?: string;
  surfaceContainerHighest?: string;
  primary?: string;
  tooltipContainer?: string;
  hoverBackgroundColor?: string;
  selectedBackgroundColor?: string;
  loaderBaseColor?: string;
  loaderHighlightColor?: string;
  brandPrimaryFont?: string;
  brandSecondaryFont?: string;
  menuOpenBackgroundColor?: string;
  containerBackground?: string;
  dividerColor?: string;
  scrimColor?: string;
  scrollbarThumbColor?: string;
  updateDotColor?: string;
}

// The primary view of the LHS. #folded and #expanded stay rendered once the
// iframe is ready so that they can cross-fade (see left_hand_side.css), so
// more than one view may be painted during a transition.
export enum LhsView {
  // The folded threads rail.
  FOLDED = 'folded',
  // The ghost loader shown while the expanded iframe loads.
  GHOST_LOADER = 'ghostLoader',
  // The error view shown when the expanded iframe failed to load.
  ERROR = 'error',
  // The expanded LHS iframe.
  EXPANDED = 'expanded',
}

export interface LeftHandSideElement {
  $: {
    folded: ThreadsRailElement,
  };
}

export class LeftHandSideElement extends CrLitElement {
  static get is() {
    return 'cr-left-hand-side';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      brandmarkPending_: {
        type: Boolean,
        reflect: true,
      },
      doodle: {type: Object},
      expandedWidth_: {type: Number},
      isDark: {
        type: Boolean,
        reflect: true,
      },
      isExpanded_: {
        type: Boolean,
        reflect: true,
      },
      isExpandedReady_: {
        type: Boolean,
        reflect: true,
      },
      isNavigating_: {
        type: Boolean,
        reflect: true,
      },
      loadError_: {type: Boolean},
      preloadStartTime_: {type: Number},
      suppressFoldedPointerHover_: {
        type: Boolean,
        reflect: true,
      },
      view_: {
        type: String,
        reflect: true,
      },
    };
  }

  accessor doodle: Doodle|null|undefined = undefined;
  accessor isDark: boolean|undefined = undefined;
  protected accessor brandmarkPending_: boolean = false;
  protected accessor expandedWidth_: number = DEFAULT_EXPANDED_LHS_WIDTH_PX;
  protected accessor isExpanded_: boolean = false;
  protected accessor isExpandedReady_: boolean = false;
  // Whether the expanded rail is fading out its contents and brandmark overlay
  // for an outgoing same-origin `atvm=4` navigation to AI Mode.
  protected accessor isNavigating_: boolean = false;
  // Whether the expanded iframe failed to load (see ThreadsRailLoadError), in
  // which case the error view replaces the ghost loader until the user retries
  // or closes the error view.
  protected accessor loadError_: boolean = false;
  // Time at which <ntp-iframe id="expanded"> was stamped into the DOM so that
  // it starts loading expandedLhsUrl_, or null while it is not stamped. Set
  // once ensureLazyLoaded() resolves on hover, focus, or expand.
  protected accessor preloadStartTime_: number|null = null;
  protected accessor suppressFoldedPointerHover_: boolean = false;
  // The primary view, reflected as the `view_` attribute so that
  // left_hand_side.css can style each view. Derived in willUpdate().
  protected accessor view_: LhsView = LhsView.FOLDED;
  protected readonly enableThreadsRailBrandmarkOverlay_: boolean =
      loadTimeData.valueExists('enableThreadsRailBrandmarkOverlay') ?
      loadTimeData.getBoolean('enableThreadsRailBrandmarkOverlay') :
      false;
  protected readonly expandedLhsUrl_: string =
      loadTimeData.getString('expandedLhsUrl');
  // Number of placeholder menu item rows in the ghost loader, from
  // LhsRailConfig.ghost_loader_menu_item_count (sanitized by
  // ntp_load_time_data.cc).
  protected readonly ghostLoaderMenuItemCount_: number =
      loadTimeData.getValue<LhsRailConfig>('lhsRailConfig')
          .ghostLoaderMenuItemCount;
  // Accessible name shared by the ghost loader region and the expanded LHS
  // iframe.
  protected readonly lhsLabel_: string =
      loadTimeData.getString('aimThreadsHistoryLabel');
  // Timeout in milliseconds after which the ghost loader shows an error view if
  // the expanded iframe has not posted NTP_LHS_READY. Disabled when <= 0; tuned
  // via NewTabPage.ThreadsRail.GhostLoaderShownDuration.
  private readonly threadsRailLoadTimeoutMs_: number =
      loadTimeData.valueExists('threadsRailLoadTimeoutMs') ?
      loadTimeData.getInteger('threadsRailLoadTimeoutMs') :
      0;
  private readonly threadsRailPreloadDebounceMs_: number =
      loadTimeData.valueExists('threadsRailPreloadDebounceMs') ?
      loadTimeData.getInteger('threadsRailPreloadDebounceMs') :
      100;
  private eventTracker_: EventTracker = new EventTracker();
  private preloadTimerId_: number|null = null;
  // Times out the ghost loader after threadsRailLoadTimeoutMs_ when > 0.
  // Running only while the ghost loader is the primary view.
  private loadTimeoutId_: number|null = null;
  // Delays an outgoing `atvm=4` navigation until the fade-out transition
  // finishes, when that transition is displayed.
  private navigateTimerId_: number|null = null;
  private isFoldedHovered_: boolean = false;
  private isFoldedFocused_: boolean = false;
  private hoverStartTime_: number|null = null;
  // Longest completed hover/focus interval on the folded rail, or null if none
  // has completed yet. Together with the active interval, this is recorded on
  // first expand or on pagehide to tune threadsRailPreloadDebounceMs_.
  private longestHoverDurationMs_: number|null = null;
  // Whether the user has requested to expand the LHS at least once.
  private hasExpanded_: boolean = false;
  private ghostLoaderShownTime_: number|null = null;
  private lastHiddenTime_: number|null = null;
  private hadFocusBeforeUpdate_: boolean = false;
  // Whether the most recent expand or close action used keyboard/a11y input
  // (so initial expanded focus and restored folded focus should show a visible
  // focus indicator).
  private focusVisible_: boolean = false;

  override connectedCallback() {
    super.connectedCallback();
    if (!this.expandedLhsUrl_) {
      return;
    }
    this.eventTracker_.add(window, 'message', this.onMessage_);
    this.eventTracker_.add(
        ColorChangeUpdater.forDocument().eventTarget, COLOR_PROVIDER_CHANGED,
        this.postThemeColors_);
    this.eventTracker_.add(
        document, 'visibilitychange', this.onVisibilityChange_);
    this.eventTracker_.add(window, 'pagehide', this.onPageHide_);
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.eventTracker_.removeAll();
    this.resetNavigation_();
    this.suppressFoldedPointerHover_ = false;
    this.cancelPreloadTimer_();
    this.cancelLoadTimeout_();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('isExpanded_')) {
      this.unsuppressFoldedPointerHover_();
      if (this.isExpanded_) {
        this.endHoverInterval_();
      } else if (changedPrivateProperties.get('isExpanded_') === true) {
        // Suppress pointer hit-testing on the folded rail / brandmark when
        // collapsing out of the expanded OOPIF until the next real pointer
        // event, so Blink's post-layout hover recomputation at a stale
        // pre-OOPIF mouse coordinate does not trigger :hover or native
        // tooltips.
        this.suppressFoldedPointerHover_ = true;
        this.eventTracker_.add(
            window, 'pointermove', this.unsuppressFoldedPointerHover_);
        this.eventTracker_.add(
            window, 'pointerdown', this.unsuppressFoldedPointerHover_);
      }
    }
    this.brandmarkPending_ = this.enableThreadsRailBrandmarkOverlay_ &&
        (this.isDark === undefined || this.doodle === undefined);
    this.view_ = this.getVisibleView_();
    if (this.view_ !== LhsView.EXPANDED) {
      this.resetNavigation_();
    }
    if (changedPrivateProperties.get('view_') === LhsView.ERROR &&
        this.view_ !== LhsView.ERROR) {
      this.loadError_ = false;
      if (!this.isExpandedReady_) {
        // Discard the failed iframe so that the next load starts fresh.
        this.preloadStartTime_ = null;
      }
    }
    this.hadFocusBeforeUpdate_ = this.shadowRoot.activeElement !== null;
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('view_')) {
      if (this.view_ === LhsView.EXPANDED) {
        recordBoolean('NewTabPage.ThreadsRail.ExpandedShown', true);
      }
      if (this.view_ === LhsView.GHOST_LOADER) {
        this.ghostLoaderShownTime_ = WindowProxy.getInstance().now();
        if (this.threadsRailLoadTimeoutMs_ > 0) {
          this.startLoadTimeout_();
        }
        this.preloadExpanded_();
      } else {
        this.cancelLoadTimeout_();
        if (this.ghostLoaderShownTime_ !== null) {
          // Record how long the ghost loader was shown, until the expanded
          // iframe or the error view replaced it or the LHS was collapsed.
          this.recordLatency_(
              'NewTabPage.ThreadsRail.GhostLoaderShownDuration',
              this.ghostLoaderShownTime_, WindowProxy.getInstance().now());
          this.ghostLoaderShownTime_ = null;
        }
      }
    }
    if (changedPrivateProperties.has('expandedWidth_')) {
      this.style.setProperty(
          '--cr-left-hand-side-expanded-width',
          `${Math.round(this.expandedWidth_)}px`);
    }
    if (changedPrivateProperties.has('view_') &&
        (changedPrivateProperties.get('view_') === LhsView.FOLDED ||
         this.hadFocusBeforeUpdate_)) {
      this.focusView_();
    }
  }

  // Returns the primary view to show. Every view in getHtml() is inert unless
  // it is the primary view. Opacity and visibility for the cross-fade between
  // views, including hiding the folded rail while the ghost loader replaces
  // it, are handled in left_hand_side.css.
  private getVisibleView_(): LhsView {
    if (!this.isExpanded_) {
      return LhsView.FOLDED;
    }
    if (this.loadError_) {
      return LhsView.ERROR;
    }
    return this.isExpandedReady_ ? LhsView.EXPANDED : LhsView.GHOST_LOADER;
  }

  private getBrandmark_(): LhsBrandmarkElement|null {
    return this.shadowRoot.querySelector<LhsBrandmarkElement>('#brandmark');
  }

  // Returns the expanded LHS iframe, or null while it is not in the DOM. It is
  // only stamped once the folded rail is hovered, focused, or expanded (see
  // getHtml()), so that the embedded page is not loaded until the user
  // interacts with the rail.
  private getExpandedIframe_(): IframeElement|null {
    return this.shadowRoot.querySelector<IframeElement>('#expanded');
  }

  private focusView_() {
    switch (this.view_) {
      case LhsView.FOLDED:
        if (!this.getBrandmark_()?.focusHoverItem(this.focusVisible_)) {
          this.$.folded.focusItemWithAction(
              LhsClientAction.EXPAND_RAIL, this.focusVisible_);
        }
        break;
      case LhsView.GHOST_LOADER: {
        // On keyboard/a11y open, focus the close button so Enter closes the
        // loading sidebar immediately; on pointer open, focus the outer
        // #ghostLoader region so the close button is reached on the next Tab.
        if (this.focusVisible_) {
          this.shadowRoot.querySelector('ntp-lhs-ghost-loader')
              ?.focusCloseButton();
        } else {
          this.shadowRoot.querySelector<HTMLElement>('#ghostLoader')?.focus();
        }
        break;
      }
      case LhsView.ERROR:
        this.shadowRoot.querySelector<HTMLElement>('#errorView')?.focus();
        break;
      case LhsView.EXPANDED: {
        const expanded = this.getExpandedIframe_();
        expanded?.focus();
        if (this.focusVisible_) {
          const message: ChromeToSearchLhsMessage = {
            type: NtpLhsMessageType.NTP_LHS_FOCUS,
          };
          expanded?.postMessage(message);
        }
        break;
      }
      default:
        assertNotReachedCase(this.view_);
    }
  }

  protected onFoldedPointerenter_() {
    if (this.isExpanded_) {
      return;
    }
    this.isFoldedHovered_ = true;
    this.onFoldedInteractionStart_();
  }

  protected onFoldedPointerleave_(e: PointerEvent) {
    if (this.isWithinFoldedRail_(e.relatedTarget)) {
      return;
    }
    this.isFoldedHovered_ = false;
    this.onFoldedInteractionEnd_();
  }

  protected onFoldedFocusin_() {
    if (this.isExpanded_) {
      return;
    }
    this.isFoldedFocused_ = true;
    this.onFoldedInteractionStart_();
  }

  protected onFoldedFocusout_(e: FocusEvent) {
    // focusout bubbles from the rail's children, and moving focus between
    // #brandmark and #folded fires focusout then focusin. Ignore it so that the
    // hover/focus interval and preload timer are not interrupted while focus
    // stays in the rail.
    if (this.isWithinFoldedRail_(e.relatedTarget)) {
      return;
    }
    this.isFoldedFocused_ = false;
    this.onFoldedInteractionEnd_();
  }

  // Returns whether `target` is inside the folded rail or its brandmark
  // overlay, so transitions between them do not interrupt an active hover/focus
  // interval or pending preload timer.
  private isWithinFoldedRail_(target: EventTarget|null): boolean {
    if (!(target instanceof Node)) {
      return false;
    }
    const brandmark = this.getBrandmark_();
    return this.$.folded.contains(target) ||
        (!!brandmark && brandmark.contains(target));
  }

  // Starts a hover/focus interval on the folded rail, unless one is already
  // active, and schedules the preload.
  private onFoldedInteractionStart_() {
    if (this.hoverStartTime_ === null) {
      this.hoverStartTime_ = WindowProxy.getInstance().now();
    }
    this.schedulePreloadExpanded_();
  }

  // Ends the hover/focus interval and cancels the preload timer once the folded
  // rail is neither hovered nor focused.
  private onFoldedInteractionEnd_() {
    if (this.isFoldedHovered_ || this.isFoldedFocused_) {
      return;
    }
    this.endHoverInterval_();
    this.cancelPreloadTimer_();
  }

  // Folds the active hover/focus interval, if any, into
  // longestHoverDurationMs_ and clears the folded hover/focus flags.
  private endHoverInterval_() {
    this.isFoldedHovered_ = false;
    this.isFoldedFocused_ = false;
    this.longestHoverDurationMs_ = this.getLongestHoverDurationMs_();
    this.hoverStartTime_ = null;
  }

  // Returns the longest continuous hover/focus interval on the folded rail so
  // far, including the active one, or null if the rail was never hovered or
  // focused.
  private getLongestHoverDurationMs_(): number|null {
    if (this.hoverStartTime_ === null) {
      return this.longestHoverDurationMs_;
    }
    return Math.max(
        this.longestHoverDurationMs_ ?? 0,
        WindowProxy.getInstance().now() - this.hoverStartTime_);
  }

  // Clicks on the non-focusable rail background are always pointer clicks
  // (keyboard users activate the expand button via `onExpandRail_`).
  protected onFoldedClick_() {
    this.expand_(false);
  }

  protected onExpandRail_(e: CustomEvent<MouseEvent>) {
    this.expand_(isNonPointerClick(e.detail));
  }

  // Lets the user close the rail from the ghost loader or error view, e.g. when
  // the expanded LHS iframe does not load.
  protected onCloseRail_(e: CustomEvent<MouseEvent>) {
    this.focusVisible_ = isNonPointerClick(e.detail);
    this.isExpanded_ = false;
  }

  // Shows the expanded LHS iframe if it finished loading while the error view
  // was up; otherwise reloads it when the user clicks "Try again" while online.
  protected onRetryLoad_() {
    recordBoolean('NewTabPage.ThreadsRail.LoadErrorRetried', true);
    this.updateLoadError_();
  }

  // Updates `loadError_` based on connectivity: shows the error view instead
  // of the ghost loader when the expanded iframe is not ready and the browser
  // is offline, and clears it otherwise.
  private updateLoadError_() {
    const isOfflineError =
        !this.isExpandedReady_ && !WindowProxy.getInstance().onLine;
    if (isOfflineError && !this.loadError_) {
      this.recordLoadError_(ThreadsRailLoadError.OFFLINE);
    }
    this.loadError_ = isOfflineError;
  }

  private recordLoadError_(reason: ThreadsRailLoadError) {
    recordEnumeration(
        'NewTabPage.ThreadsRail.LoadError', reason,
        ThreadsRailLoadError.MAX_VALUE + 1);
  }

  private startLoadTimeout_() {
    this.cancelLoadTimeout_();
    this.loadTimeoutId_ = WindowProxy.getInstance().setTimeout(() => {
      // Any in-flight iframe stays mounted so it can finish loading in the
      // background and appear immediately when the user retries.
      this.recordLoadError_(ThreadsRailLoadError.TIMEOUT);
      this.loadError_ = true;
    }, this.threadsRailLoadTimeoutMs_);
  }

  private cancelLoadTimeout_() {
    if (this.loadTimeoutId_ !== null) {
      WindowProxy.getInstance().clearTimeout(this.loadTimeoutId_);
      this.loadTimeoutId_ = null;
    }
  }

  private schedulePreloadExpanded_() {
    if (this.preloadStartTime_ !== null) {
      return;
    }
    if (this.preloadTimerId_ !== null) {
      return;
    }
    if (!WindowProxy.getInstance().onLine) {
      return;
    }
    if (this.threadsRailPreloadDebounceMs_ <= 0) {
      this.preloadExpanded_();
      return;
    }
    this.preloadTimerId_ = WindowProxy.getInstance().setTimeout(() => {
      this.preloadTimerId_ = null;
      this.preloadExpanded_();
    }, this.threadsRailPreloadDebounceMs_);
  }

  private cancelPreloadTimer_() {
    if (this.preloadTimerId_ !== null) {
      WindowProxy.getInstance().clearTimeout(this.preloadTimerId_);
      this.preloadTimerId_ = null;
    }
  }

  // Returns whether the outgoing fade-out transition in left_hand_side.css is
  // displayed. Matches `@container not style(--cr-animations-disabled: 1)`.
  private shouldAnimateNavigateFadeOut_(): boolean {
    return getComputedStyle(this)
               .getPropertyValue('--cr-animations-disabled')
               .trim() !== '1';
  }

  private handleNavigate_(rawUrl: string, expectedOrigin: string) {
    if (this.isNavigating_) {
      return;
    }
    let url: URL;
    try {
      url = new URL(rawUrl);
    } catch {
      return;
    }
    if (url.protocol !== 'http:' && url.protocol !== 'https:') {
      return;
    }
    recordThreadsRailExpandedAction(ThreadsRailExpandedAction.NAVIGATE_CLICKED);
    const shouldFadeOut = this.getVisibleView_() === LhsView.EXPANDED &&
        url.origin === expectedOrigin &&
        url.searchParams.get('atvm') === ATVM_OPEN_WITH_FADE_IN_VALUE &&
        this.shouldAnimateNavigateFadeOut_();
    if (!shouldFadeOut) {
      WindowProxy.getInstance().navigate(rawUrl);
      return;
    }
    this.isNavigating_ = true;
    this.navigateTimerId_ = WindowProxy.getInstance().setTimeout(() => {
      this.navigateTimerId_ = null;
      WindowProxy.getInstance().navigate(rawUrl);
    }, NAVIGATE_FADE_OUT_DURATION_MS);
  }

  private resetNavigation_() {
    this.isNavigating_ = false;
    if (this.navigateTimerId_ !== null) {
      WindowProxy.getInstance().clearTimeout(this.navigateTimerId_);
      this.navigateTimerId_ = null;
    }
  }

  private unsuppressFoldedPointerHover_ = () => {
    this.eventTracker_.remove(window, 'pointermove');
    this.eventTracker_.remove(window, 'pointerdown');
    this.suppressFoldedPointerHover_ = false;
  };

  private async preloadExpanded_() {
    if (this.preloadStartTime_ !== null || !WindowProxy.getInstance().onLine) {
      return;
    }
    // <ntp-iframe> is defined in the lazily loaded bundle, which may not have
    // been loaded yet if the folded rail is hovered or clicked right after the
    // NTP loads.
    await WindowProxy.getInstance().ensureLazyLoaded();
    // A concurrent call (e.g. a click while the hover preload is awaiting
    // above) may have stamped the iframe already.
    if (this.preloadStartTime_ === null) {
      this.preloadStartTime_ = WindowProxy.getInstance().now();
    }
  }

  private expand_(focusVisible: boolean) {
    if (!this.hasExpanded_) {
      this.hasExpanded_ = true;
      // Record whether the expanded iframe was already preloaded and ready at
      // the first expand request, i.e. whether the ghost loader is skipped.
      recordBoolean(
          'NewTabPage.ThreadsRail.FirstExpandWasPreloaded',
          this.isExpandedReady_);
      const longestHoverDurationMs = this.getLongestHoverDurationMs_();
      if (longestHoverDurationMs !== null) {
        // Record the longest continuous hover/focus on the folded rail before
        // the first expand request, to tune threadsRailPreloadDebounceMs_.
        recordDuration(
            'NewTabPage.ThreadsRail.LongestFocusDurationBeforeExpand',
            longestHoverDurationMs);
      }
    }
    this.cancelPreloadTimer_();
    this.updateLoadError_();
    this.focusVisible_ = focusVisible;
    this.isExpanded_ = true;
  }

  private onMessage_ = (event: MessageEvent) => {
    const expectedOrigin = new URL(this.expandedLhsUrl_).origin;
    if (event.origin !== expectedOrigin) {
      return;
    }

    const iframe =
        this.getExpandedIframe_()?.shadowRoot.querySelector('iframe');
    if (!iframe || event.source !== iframe.contentWindow) {
      return;
    }

    const data = event.data as SearchToChromeLhsMessage | null;
    if (typeof data !== 'object' || !data) {
      return;
    }

    switch (data.type) {
      case NtpLhsMessageType.NTP_LHS_READY: {
        // Search posts NTP_LHS_READY once on initial mount; guard with
        // !isExpandedReady_ to ensure at most one sample per NTP.
        if (!this.isExpandedReady_) {
          recordBoolean('NewTabPage.ThreadsRail.ExpandedIframeLoaded', true);
          // The iframe only exists once stamped, see getHtml().
          assert(this.preloadStartTime_ !== null);
          // Record time from the expanded iframe being stamped until
          // NTP_LHS_READY.
          this.recordLatency_(
              'NewTabPage.ThreadsRail.IframeLoadLatency',
              this.preloadStartTime_, WindowProxy.getInstance().now());
        }
        this.postThemeColors_();
        this.expandedWidth_ = typeof data.width === 'number' && data.width > 0 ?
            data.width :
            DEFAULT_EXPANDED_LHS_WIDTH_PX;
        this.isExpandedReady_ = true;
        break;
      }
      case NtpLhsMessageType.NTP_LHS_CLOSE: {
        if (this.isExpanded_) {
          recordThreadsRailExpandedAction(
              ThreadsRailExpandedAction.CLOSE_CLICKED);
        }
        if (typeof data.focusVisible === 'boolean') {
          this.focusVisible_ = data.focusVisible;
        }
        this.isExpanded_ = false;
        break;
      }
      case NtpLhsMessageType.NTP_LHS_NEW_THREAD: {
        recordThreadsRailExpandedAction(
            ThreadsRailExpandedAction.NEW_THREAD_CLICKED);
        this.fire('open-composebox');
        break;
      }
      case NtpLhsMessageType.NTP_LHS_NAVIGATE: {
        this.handleNavigate_(data.url, expectedOrigin);
        break;
      }
      default:
        break;
    }
  };

  // Tracks when the NTP was last hidden (e.g. the user switched tabs), so that
  // latency samples spanning background time can be dropped in
  // recordLatency_(). Also ends the active hover/focus interval and cancels a
  // pending preload, since the user no longer dwells on the folded rail while
  // the page is hidden.
  private onVisibilityChange_ = () => {
    if (document.visibilityState === 'hidden') {
      this.lastHiddenTime_ = WindowProxy.getInstance().now();
      this.endHoverInterval_();
      this.cancelPreloadTimer_();
    }
  };

  // Records the longest continuous hover/focus on the folded rail if the NTP
  // is closed or navigated away from without the LHS ever being expanded. Its
  // distribution against LongestFocusDurationBeforeExpand is used to tune
  // threadsRailPreloadDebounceMs_.
  private onPageHide_ = () => {
    if (this.hasExpanded_) {
      return;
    }
    const longestHoverDurationMs = this.getLongestHoverDurationMs_();
    if (longestHoverDurationMs !== null) {
      recordDuration(
          'NewTabPage.ThreadsRail.LongestFocusDurationWithoutExpand',
          longestHoverDurationMs);
    }
  };

  // Records a latency sample, unless the page is hidden now or was hidden at
  // any point since `startTime`. While hidden, the user is not waiting and
  // background throttling delays timers and rendering, so such samples would
  // inflate the latency.
  private recordLatency_(name: string, startTime: number, endTime: number) {
    if (document.visibilityState === 'hidden' ||
        (this.lastHiddenTime_ !== null && this.lastHiddenTime_ >= startTime)) {
      return;
    }
    recordDuration(name, endTime - startTime);
  }

  private postThemeColors_ = () => {
    const expanded = this.getExpandedIframe_();
    if (!expanded) {
      // Nothing to post to before the expanded iframe is stamped. The embedded
      // page asks for the theme with NTP_LHS_READY once it is loaded.
      return;
    }
    const computedStyle = getComputedStyle(this);
    const theme: NtpLhsThemePalette = {};
    for (const [key, cssVarSuffix] of Object.entries(NTP_LHS_THEME_CSS_VARS) as
         Array<[NtpLhsThemeKey, string]>) {
      theme[key] = computedStyle
                       .getPropertyValue(
                           `--color-new-tab-page-threads-rail-${cssVarSuffix}`)
                       .trim();
    }
    const iconSize = parseInt(
        getComputedStyle(this.$.folded)
            .getPropertyValue('--threads-rail-icon-size'),
        10);
    const message: ChromeToSearchLhsMessage = {
      type: NtpLhsMessageType.NTP_LHS_SET_THEME,
      theme,
      isDark: this.isDark,
      ...(iconSize > 0 ? {iconSize} : {}),
    };
    expanded.postMessage(message);
  };
}

declare global {
  interface HTMLElementTagNameMap {
    'cr-left-hand-side': LeftHandSideElement;
  }
}

customElements.define(LeftHandSideElement.is, LeftHandSideElement);
