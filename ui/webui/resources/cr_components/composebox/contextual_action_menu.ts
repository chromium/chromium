// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './icons.html.js';
import './searchbox_config_icons.html.js';
import './composebox_tab_favicon.js';
import './composebox_favicon_group.js';
import '//resources/cr_elements/icons.html.js';
import '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';

import {ComposeboxContextAddedMethod} from '//resources/cr_components/search/constants.js';
import {MojoPluralStringProxy} from '//resources/cr_components/search/mojo_plural_string_proxy.js';
import {AnchorAlignment} from '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrActionMenuElement, ShowAtPositionConfig} from '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import {I18nMixinLit} from '//resources/cr_elements/i18n_mixin_lit.js';
import {assert, assertNotReachedCase} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {getDeepActiveElement} from '//resources/js/util.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {TabAttachmentSource} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {TabInfo} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {InputState} from '//resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import {InputType, ModelMode, ToolMode} from '//resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import type {UnguessableToken} from '//resources/mojo/mojo/public/mojom/base/unguessable_token.mojom-webui.js';

import {getLoadTimeBoolean, mapMetricsSourceToTabPickerSurface, recordBoolean, recordContextAdditionMethod, recordEnumerationValue, recordSingleTabMenuItemAction, recordTabPickerTabSelected, SingleTabMenuItemAction, SingleTabType, SmartTabSharingSurface} from './common.js';
import {getCss} from './contextual_action_menu.css.js';
import {getHtml} from './contextual_action_menu.html.js';
import {WindowProxy} from './window_proxy.js';

/** The width of the dropdown menu in pixels. */
const MENU_WIDTH_PX = 190;

const SHARE_TABS_MENU_WIDTH_PX = 240;
const SHARE_TABS_FLYOUT_CLOSE_DELAY_MS = 300;
export const SHARE_TABS_FLYOUT_GAP_PX = 0;
export const DEFAULT_FLYOUT_WIDTH_PX = 320;

export const VIEWPORT_BUFFER_PX = 16;
export const MIN_MENU_HEIGHT_PX = 100;
export const SHARE_TABS_FLYOUT_MAX_HEIGHT_PX = 344;
export const SHARE_TABS_FLYOUT_INDENT_PX = 114;
// From the CSS file (default max-height):
export const DEFAULT_MAX_MENU_HEIGHT_PX = 540;

// Gap between tab shared menu and context menu in px.
const MENU_GAP = 0;

// Time in MS to associate 'PointerLeave' events with
// adding first tab.
const FIRST_TAB_DELAY = 1000;

interface ShowAtConfig {
  top?: number;
  left?: number;
  width?: number;
  height?: number;
  anchorAlignmentX?: AnchorAlignment;
  anchorAlignmentY?: AnchorAlignment;
  minX?: number;
  minY?: number;
  maxX?: number;
  maxY?: number;
  noOffset?: boolean;
}

function querySelectorAllShadows(root: Node, selector: string): HTMLElement[] {
  const results: HTMLElement[] = [];

  if (root instanceof HTMLElement && root.matches(selector)) {
    results.push(root);
  }

  if (root instanceof Element && root.shadowRoot) {
    results.push(...querySelectorAllShadows(root.shadowRoot, selector));
  }

  for (const child of root.childNodes) {
    results.push(...querySelectorAllShadows(child, selector));
  }

  return results;
}

export interface ContextualActionMenuElement {
  $: {
    menu: CrActionMenuElement,
  };
}

const ContextualActionMenuElementBase = I18nMixinLit(CrLitElement);

export class ContextualActionMenuElement extends
    ContextualActionMenuElementBase {
  static get is() {
    return 'cr-composebox-contextual-action-menu';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      fileNum: {type: Number},
      nonTabFileNum: {type: Number},
      selectedTabIds: {type: Object},
      aimThreadRestoredTabs: {type: Array},
      tabSuggestions: {type: Array},
      inputState: {type: Object},
      smartTabSharingActive: {type: Boolean},
      smartTabSharingVisible: {type: Boolean},
      tabPreviewUrl_: {type: String},
      disableAutoReposition: {type: Boolean},
      keepOpenOnResize: {type: Boolean},
      nonModal: {type: Boolean},
      useScreenBounds: {type: Boolean},
      contextManagementInComposeboxEnabled: {
        reflect: true,
        type: Boolean,
        attribute: 'context-management-enabled',
      },
      shareTabsFlyoutOpen: {
        reflect: true,
        type: Boolean,
      },
      shareTabsFlyoutPosition_: {type: String},
      sharingTabsText_: {type: String},
      isSidePanel: {type: Boolean},
      recentTabId: {type: Number},
      unboundedMenuEnabled: {
        reflect: true,
        type: Boolean,
      },
      isOpen_: {type: Boolean},
      contextMenuTooltipsEnabled: {type: Boolean},
      singleTabIndex_: {type: Number},
      singleTab_: {type: Object},
    };
  }

  accessor recentTabId: number|null = null;
  accessor fileNum: number = 0;
  accessor nonTabFileNum: number = 0;
  accessor selectedTabIds: Map<number, UnguessableToken> = new Map();
  accessor aimThreadRestoredTabs: TabInfo[] = [];
  accessor tabSuggestions: TabInfo[] = [];
  accessor inputState: InputState|null = null;
  accessor smartTabSharingActive: boolean = false;
  accessor smartTabSharingVisible: boolean = false;
  accessor contextManagementInComposeboxEnabled: boolean = false;
  accessor contextMenuTooltipsEnabled: boolean =
      getLoadTimeBoolean('composeboxContextMenuTooltipsEnabled', false);
  accessor disableAutoReposition: boolean = false;
  // Keeps the menu open when the window resizes. See
  // `CrActionMenuElement.keepOpenOnResize`.
  accessor keepOpenOnResize: boolean = false;
  // Opens the menu as a non-modal dialog, which renders in place instead of
  // in the top layer. See `CrActionMenuElement.nonModal`. Hosts that show
  // the menu inside an unbounded element need this, since the top layer
  // belongs to the host window.
  accessor nonModal: boolean = false;
  // Measures the space available to the menu against the screen instead of
  // the window. For hosts whose window is smaller than the surface the menu
  // renders in, like an unbounded element.
  accessor useScreenBounds: boolean = false;
  accessor isSidePanel: boolean = false;
  accessor shareTabsFlyoutOpen: boolean = false;
  accessor unboundedMenuEnabled: boolean = false;
  // The document's origin in screen coordinates, for hosts that embed the
  // page in a larger window, e.g. a view inside the browser window. Null
  // means the document fills its window, so the menu uses `window.screenX`
  // and `window.screenY`, which are the top-level window's origin. Not
  // reactive because it is only read when positioning the menu or flyout.
  screenOrigin: {x: number, y: number}|null = null;
  protected accessor tabPreviewUrl_: string = '';
  // Index in `tabSuggestions` of the tab backing the single tab menu item
  // (-1 if none), and the tab itself.
  protected accessor singleTabIndex_: number = -1;
  protected accessor singleTab_: TabInfo|null = null;
  protected accessor shareTabsFlyoutPosition_: string = 'right';
  protected accessor sharingTabsText_: string = '';
  private accessor isOpen_: boolean = false;

  protected readonly showContextMenuHeaders_: boolean =
      loadTimeData.getBoolean('ShowContextMenuHeaders');
  protected readonly tabsHeaderEnabled_: boolean =
      loadTimeData.getBoolean('composeboxTabsHeaderEnabled');
  private readonly tabPreviewsEnabled_: boolean =
      loadTimeData.getBoolean('composeboxShowContextMenuTabPreviews');
  private readonly maxFileCount_: number =
      loadTimeData.getInteger('composeboxFileMaxCount');
  private metricsSource_: string = loadTimeData.getString('composeboxSource');
  private readonly enableTabDeselection_: boolean =
      getLoadTimeBoolean('composeboxContextMenuEnableTabDeselection', false);
  // Whether the "single tab" arm of context management is enabled.
  private readonly singleTabMenuItemEnabled_: boolean =
      getLoadTimeBoolean('composeboxSingleTabMenuItemEnabled', false);
  private closeTimer_: number|null = null;
  private pointerOverTrigger_: boolean = false;
  private pointerOverFlyout_: boolean = false;
  private shouldResetFlyoutScroll_: boolean = true;
  private firstTabBeingAdded_: boolean = false;
  private pendingTabAddId_: number|null = null;
  private anchor_: HTMLElement|null = null;
  private wasShareTabsTriggerShown_: boolean = false;
  private wasShareTabsFlyoutOpen_: boolean = false;
  private wasSmartTabSharingOptionShown_: boolean = false;
  private onWindowBlur_ = this.close.bind(this);
  private layoutResizeObserver_?: ResizeObserver|null = null;
  private lastConfig_?: Parameters<CrActionMenuElement['showAt']>[1];
  private unboundedOpenRequestId_: number = 0;
  private repositionFocusRafId_: number|null = null;

  override connectedCallback() {
    super.connectedCallback();
    this.setAttribute('style', `--menu-gap: ${MENU_GAP}px;`);
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.repositionFocusRafId_ !== null) {
      cancelAnimationFrame(this.repositionFocusRafId_);
      this.repositionFocusRafId_ = null;
    }
    this.close();
    window.removeEventListener('blur', this.onWindowBlur_);
    if (this.layoutResizeObserver_) {
      this.layoutResizeObserver_.disconnect();
      this.layoutResizeObserver_ = null;
    }
    this.resetShareTabsFlyout_();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('tabSuggestions') ||
        changedProperties.has('recentTabId')) {
      this.singleTabIndex_ = this.computeSingleTabIndex_();
      this.singleTab_ = this.singleTabIndex_ === -1 ?
          null :
          (this.tabSuggestions[this.singleTabIndex_] ?? null);
    }

    if (!this.closeMenuOnSelect_ && changedProperties.has('selectedTabIds') &&
        this.pendingTabAddId_ !== null) {
      if (this.selectedTabIds.has(this.pendingTabAddId_)) {
        // Tab was added. Start the timer now to ignore pointerleave.
        this.firstTabBeingAdded_ = true;
        WindowProxy.getInstance().setTimeout(() => {
          this.firstTabBeingAdded_ = false;
          if (!this.pointerOverTrigger_ && !this.pointerOverFlyout_) {
            this.scheduleCloseTimer_();
          }
        }, FIRST_TAB_DELAY);
        this.pendingTabAddId_ = null;
      }
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    if (changedProperties.has('unboundedMenuEnabled') &&
        this.unboundedMenuEnabled) {
      // CrActionMenuElement.setUnbounded() is one-way; unboundedMenuEnabled is
      // a static feature-flag gate and is not toggled back to false.
      void this.$.menu.setUnbounded();
    }

    if (this.contextManagementInComposeboxEnabled) {
      if (changedProperties.has('selectedTabIds') ||
          changedProperties.has('aimThreadRestoredTabs')) {
        this.updateSharingTabsText_();
      }
      this.manageShareTabsInitialFocus_(changedProperties);
    }

    if (changedProperties.has('shareTabsFlyoutOpen') &&
        this.shareTabsFlyoutOpen) {
      this.updateFlyoutPosition_();
    }

    if (changedProperties.has('tabSuggestions') ||
        changedProperties.has('inputState')) {
      this.updateScrollable_();

      if (this.open && this.anchor_) {
        if (changedProperties.has('tabSuggestions') &&
            !this.shareTabsFlyoutOpen && !this.unboundedMenuEnabled) {
          this.showAt(this.anchor_);
        } else {
          this.reapplyPosition_();
        }
      }
      if (this.shareTabsFlyoutOpen) {
        this.updateFlyoutPosition_();
      }
    }

    const isShownNow = this.isOpen_ &&
        this.isInputTypeAllowed_(InputType.kBrowserTab) &&
        this.contextManagementInComposeboxEnabled &&
        (this.tabSuggestions?.length > 0 || this.smartTabSharingActive) &&
        !(this.smartTabSharingVisible && this.smartTabSharingActive);

    if (isShownNow && !this.wasShareTabsTriggerShown_) {
      recordBoolean(
          'ContextualSearch.AddTabsButton.Shown.' + this.metricsSource_, true);
    }
    this.wasShareTabsTriggerShown_ = isShownNow;

    const isFlyoutOpenNow = this.contextManagementInComposeboxEnabled &&
        this.shareTabsFlyoutOpen && this.tabSuggestions &&
        this.tabSuggestions.length > 0;

    if (isFlyoutOpenNow && !this.wasShareTabsFlyoutOpen_) {
      recordBoolean(
          'ContextualSearch.AddTabsFlyout.Shown.' + this.metricsSource_, true);
    }
    this.wasShareTabsFlyoutOpen_ = isFlyoutOpenNow;

    const isOptionVisibleDirectly = this.isOpen_ &&
        this.smartTabSharingVisible && this.smartTabSharingActive;
    const isOptionVisibleInFlyout =
        isFlyoutOpenNow && this.smartTabSharingVisible;

    if ((isOptionVisibleDirectly || isOptionVisibleInFlyout) &&
        !this.wasSmartTabSharingOptionShown_) {
      let surface: SmartTabSharingSurface|null = null;
      if (this.metricsSource_ === 'NewTabPage' ||
          this.metricsSource_ === 'Omnibox') {
        surface = SmartTabSharingSurface.OMNIBOX_COMPOSEBOX;
      } else if (this.metricsSource_ === 'ContextualTasks') {
        surface = SmartTabSharingSurface.CONTEXTUAL_SEARCHBOX;
      }
      if (surface !== null) {
        recordEnumerationValue(
            'ContextualSearch.SmartTabSharing.MenuOptionShown', surface,
            SmartTabSharingSurface.MAX_VALUE + 1);
        this.wasSmartTabSharingOptionShown_ = true;
      }
    }
  }
  get open(): boolean {
    return this.$.menu.open;
  }

  close() {
    this.unboundedOpenRequestId_++;
    this.$.menu.close(!this.isConnected);
  }

  private setShareTabsFlyoutOpen_(open: boolean) {
    if (this.shareTabsFlyoutOpen === open) {
      return;
    }
    this.shareTabsFlyoutOpen = open;
    this.fire('share-tabs-flyout-open-changed', {open});
  }

  // Only close menu if the context management flag and the
  // `keepMenuOpenOnTabSelectForRealbox` param are enabled.
  private get closeMenuOnSelect_(): boolean {
    return this.contextManagementInComposeboxEnabled &&
        !getLoadTimeBoolean('keepMenuOpenOnTabSelectForRealbox', false);
  }

  private get supportedTools_(): Map<number, {
    icon: string,
  }> {
    return new Map([
      [
        ToolMode.kImageGen,
        {
          icon: 'composebox:nanoBanana-custom',
        },
      ],
      [
        ToolMode.kDeepSearch,
        {
          icon: 'composebox:travel-explore',
        },
      ],
      [
        ToolMode.kCanvas,
        {
          icon: 'composebox:draft-spark',
        },
      ],
    ]);
  }

  /**
   * Re-pins the open dialog to the anchor's current rect using `lastConfig_`
   * without re-evaluating above/below/beside placement (unlike `reposition()`).
   */
  private reapplyPosition_() {
    if (!this.anchor_ || !this.open || !this.lastConfig_) {
      return;
    }
    const rect = this.anchor_.getBoundingClientRect();
    if (rect.width === 0 && rect.height === 0 && rect.top === 0 &&
        rect.left === 0) {
      return;
    }
    const height = rect.height;

    if (this.isUnboundedDialog_()) {
      // Unbounded menus use CSS anchor positioning; do not stamp JS inline
      // coordinates via positionDialog_().
      if (this.shareTabsFlyoutOpen) {
        this.updateFlyoutPosition_();
      }
      return;
    }

    const doc = document.scrollingElement || document.documentElement;
    const scrollLeft = doc.scrollLeft;
    const scrollTop = doc.scrollTop;

    const config: ShowAtPositionConfig = {
      ...this.lastConfig_,
      top: rect.top + scrollTop,
      left: rect.left + scrollLeft,
      height: height,
      width: rect.width,
    };

    ((this.$.menu as unknown) as {
      positionDialog_: (c: ShowAtPositionConfig) => void,
    }).positionDialog_(config);
    if (this.shareTabsFlyoutOpen) {
      this.updateFlyoutPosition_();
    }
  }

  getDialog(): HTMLDialogElement {
    return this.$.menu.getDialog();
  }

  private computeMenuWidth_(): number {
    return this.contextManagementInComposeboxEnabled ?
        SHARE_TABS_MENU_WIDTH_PX :
        MENU_WIDTH_PX;
  }

  // The area the menu can render in, in client coordinates: the window, or
  // the screen with `useScreenBounds`.
  private getViewport_():
      {top: number, left: number, bottom: number, right: number} {
    if (!this.useScreenBounds) {
      return {
        top: 0,
        left: 0,
        bottom: window.innerHeight,
        right: window.innerWidth,
      };
    }
    // `availLeft` and `availTop` are non-zero on secondary displays and when
    // a taskbar or shelf sits on the left or top edge.
    const screen =
        window.screen as Screen & {availLeft?: number, availTop?: number};
    const availLeft = screen.availLeft ?? 0;
    const availTop = screen.availTop ?? 0;
    const origin = this.getScreenOrigin_();
    return {
      top: availTop - origin.y,
      left: availLeft - origin.x,
      bottom: availTop + screen.availHeight - origin.y,
      right: availLeft + screen.availWidth - origin.x,
    };
  }

  // Returns the document's origin in screen coordinates. See `screenOrigin`.
  private getScreenOrigin_(): {x: number, y: number} {
    return this.screenOrigin ?? {x: window.screenX, y: window.screenY};
  }

  // Determines where menu can be placed automatically by renderer
  // based on the menu's set max/min heights.
  private constrainMenuHeight_(maxHeight: number) {
    // Height limit is either the constant, or viewport/screen size (minus
    // buffer).
    const viewport = this.getViewport_();
    const boundHeight = this.unboundedMenuEnabled ?
        window.screen.availHeight :
        viewport.bottom - viewport.top;
    const defaultMaxHeight =
        Math.min(DEFAULT_MAX_MENU_HEIGHT_PX, boundHeight - VIEWPORT_BUFFER_PX);
    // Cap menu height based on the limit. Make sure it is above minimum.
    const constrainedHeight =
        Math.max(MIN_MENU_HEIGHT_PX, Math.min(defaultMaxHeight, maxHeight));
    // Always set the max height, even if the current height is smaller
    // than the max height in case later asynchronous suggestion loading
    // creates larger height, which will cause the menu to overlap with the plus
    // button.
    this.$.menu.style.setProperty(
        '--contextual-menu-max-height', `${constrainedHeight}px`);
  }

  private computeHorizontalLimit_(iconRect: DOMRect): number {
    let limitX = this.getViewport_().right;
    const obstacleButtons = querySelectorAllShadows(
        document.body,
        '#voiceSearchButton, .voice-icon, #voiceSearch, #lensSearchButton, #lensIcon, .lens-icon');

    for (const btn of obstacleButtons) {
      const btnRect = btn.getBoundingClientRect();
      if (btnRect.width > 0 && btnRect.height > 0) {
        // Only consider obstacles that are in the same rough horizontal
        // row/band as the anchor
        if (btnRect.bottom > iconRect.top - 20 &&
            btnRect.top < iconRect.bottom + 20) {
          if (btnRect.left > iconRect.left) {
            limitX = Math.min(limitX, btnRect.left);
          }
        }
      }
    }
    return limitX;
  }

  /**
   * Re-evaluates menu placement (above, below, or beside the anchor) and
   * height constraints against the current viewport while the menu is open,
   * without resetting open-session state or metrics. Preserves focus within
   * the menu. Optionally updates the anchor element if re-rendered.
   */
  reposition(anchor?: HTMLElement) {
    const target = anchor ?? this.anchor_;
    if (!this.open || !target) {
      return;
    }
    this.anchor_ = target;
    // Placing the menu via `this.$.menu.showAt()` moves focus to it, as when
    // it opens. Keep the user's place in the menu instead.
    const focused = getDeepActiveElement();
    const keepFocus =
        focused instanceof HTMLElement && this.shadowRoot.contains(focused);
    if (this.placeAt_(target)) {
      this.updateScrollable_();
    }
    if (keepFocus) {
      focused.focus();
      if (this.repositionFocusRafId_ !== null) {
        cancelAnimationFrame(this.repositionFocusRafId_);
      }
      // `showAt()` may also focus the first item on the next frame.
      this.repositionFocusRafId_ = requestAnimationFrame(() => {
        this.repositionFocusRafId_ = null;
        if (this.open && focused.isConnected) {
          focused.focus();
        }
      });
    }
  }

  showAt(anchor: HTMLElement) {
    const wasOpen = this.open;
    if (!wasOpen) {
      this.wasSmartTabSharingOptionShown_ = false;
      this.shouldResetFlyoutScroll_ = true;
    }
    this.anchor_ = anchor;
    if (!this.placeAt_(anchor)) {
      return;
    }
    if (wasOpen) {
      this.updateScrollable_();
    } else {
      this.finalizeMenuOpen_();
    }
  }

  /**
   * Places the menu relative to `anchor`. Returns true when the bounded menu
   * was placed synchronously and the caller should finish post-placement work
   * (`finalizeMenuOpen_()` or `updateScrollable_()`), or false if placement was
   * skipped (empty rect) or handled by the unbounded path.
   */
  private placeAt_(anchor: HTMLElement): boolean {
    const rect = anchor.getBoundingClientRect();
    if (rect.width === 0 && rect.height === 0 && rect.top === 0 &&
        rect.left === 0) {
      return false;
    }

    const menuWidth = this.computeMenuWidth_();
    // Clear any previous max height limit before measuring natural full height.
    this.$.menu.style.removeProperty('--contextual-menu-max-height');

    if (this.unboundedMenuEnabled &&
        'showUnboundedElement' in HTMLElement.prototype) {
      if (!this.$.menu.getDialog().hasAttribute('unbounded')) {
        void this.ensureUnboundedAndOpen_(anchor);
        return false;
      }
      this.openUnboundedMenu_(anchor);
      return false;
    }

    // Show the menu initially to render it and measure its natural height.
    this.$.menu.showAt(anchor, {
      width: menuWidth,
      anchorAlignmentX: AnchorAlignment.AFTER_START,
      anchorAlignmentY: AnchorAlignment.AFTER_END,
      noOffset: true,
    });
    this.isOpen_ = true;
    const iconElement = anchor.querySelector('#entrypointIcon') || anchor;
    const iconRect = iconElement.getBoundingClientRect();

    const viewport = this.getViewport_();
    const spaceBelow = viewport.bottom - rect.bottom;
    const spaceAbove = rect.top - viewport.top;

    const fullMenuHeight = this.$.menu.getDialog().scrollHeight;
    const requiredHeight = fullMenuHeight + VIEWPORT_BUFFER_PX;

    const doc = document.scrollingElement || document.documentElement;
    const scrollLeft = doc.scrollLeft;
    const scrollTop = doc.scrollTop;
    // Without `useScreenBounds`, the document's client area, which excludes
    // scrollbars.
    const viewportRight =
        this.useScreenBounds ? viewport.right : doc.clientWidth;
    const viewportBottom =
        this.useScreenBounds ? viewport.bottom : doc.clientHeight;

    let config: ShowAtConfig = {
      width: menuWidth,
      noOffset: true,
      minX: scrollLeft + viewport.left + VIEWPORT_BUFFER_PX,
      minY: scrollTop + viewport.top + VIEWPORT_BUFFER_PX,
      maxX: scrollLeft + viewportRight - VIEWPORT_BUFFER_PX,
      maxY: scrollTop + viewportBottom - VIEWPORT_BUFFER_PX,
    };

    if (spaceBelow >= requiredHeight) {
      this.constrainMenuHeight_(spaceBelow - VIEWPORT_BUFFER_PX);
      config = {
        ...config,
        anchorAlignmentX: AnchorAlignment.AFTER_START,
        anchorAlignmentY: AnchorAlignment.AFTER_END,
      };
    } else if (spaceAbove >= requiredHeight) {
      this.constrainMenuHeight_(spaceAbove - VIEWPORT_BUFFER_PX);
      config = {
        ...config,
        anchorAlignmentX: AnchorAlignment.AFTER_START,
        anchorAlignmentY: AnchorAlignment.BEFORE_START,
      };
    } else {
      // Neither below nor above has enough space for the full menu.
      let shouldAnchorRight = Math.max(spaceBelow, spaceAbove) < requiredHeight;
      const horizontalLimit = this.computeHorizontalLimit_(iconRect);
      // iconRect.right is the left edge of the right-anchored menu.
      const menuRight = iconRect.right + menuWidth;
      if (menuRight > horizontalLimit - VIEWPORT_BUFFER_PX) {
        shouldAnchorRight = false;
      }

      if (shouldAnchorRight) {
        const availableSpace =
            viewport.bottom - viewport.top - VIEWPORT_BUFFER_PX * 2;
        // With `useScreenBounds`, always set the max height so the menu
        // can't grow past the screen when suggestions load later.
        if (this.useScreenBounds || fullMenuHeight > availableSpace) {
          this.constrainMenuHeight_(availableSpace);
        }

        config = {
          ...config,
          top: iconRect.top,
          left: iconRect.left,
          width: iconRect.width,
          height: iconRect.height,
          anchorAlignmentX: AnchorAlignment.AFTER_END,
          anchorAlignmentY: AnchorAlignment.AFTER_START,
        };
      } else {
        const anchorAlignmentY = spaceBelow >= spaceAbove ?
            AnchorAlignment.AFTER_END :
            AnchorAlignment.BEFORE_START;
        const availableSpace = anchorAlignmentY === AnchorAlignment.AFTER_END ?
            spaceBelow :
            spaceAbove;
        this.constrainMenuHeight_(availableSpace - VIEWPORT_BUFFER_PX);

        config = {
          ...config,
          anchorAlignmentX: AnchorAlignment.AFTER_START,
          anchorAlignmentY,
        };
      }
    }

    // Position the menu using the finalized alignment.
    this.lastConfig_ = config;
    this.$.menu.showAt(anchor, config);
    this.reapplyPosition_();
    return true;
  }

  private async ensureUnboundedAndOpen_(anchor: HTMLElement) {
    const requestId = ++this.unboundedOpenRequestId_;
    await this.$.menu.setUnbounded();
    if (!this.isConnected || !anchor.isConnected ||
        requestId !== this.unboundedOpenRequestId_) {
      return;
    }
    this.openUnboundedMenu_(anchor);
  }

  private openUnboundedMenu_(anchor: HTMLElement) {
    const wasOpen = this.open;
    this.constrainMenuHeight_(window.screen.availHeight - VIEWPORT_BUFFER_PX);
    const config: ShowAtConfig = {
      anchorAlignmentX: AnchorAlignment.AFTER_START,
      anchorAlignmentY: AnchorAlignment.AFTER_END,
      noOffset: true,
    };
    this.lastConfig_ = config;
    if (wasOpen) {
      this.reapplyPosition_();
    } else {
      this.$.menu.showAt(anchor, config);
    }
    this.isOpen_ = true;
    if (!wasOpen) {
      this.finalizeMenuOpen_();
    }
  }

  private finalizeMenuOpen_() {
    window.addEventListener('blur', this.onWindowBlur_);

    if (this.layoutResizeObserver_) {
      this.layoutResizeObserver_.disconnect();
    }
    this.layoutResizeObserver_ = new ResizeObserver(() => {
      this.reapplyPosition_();
    });
    this.layoutResizeObserver_.observe(document.body);
    if (this.isUnboundedDialog_()) {
      this.layoutResizeObserver_.observe(this.$.menu.getDialog());
    }

    if (this.contextManagementInComposeboxEnabled) {
      this.updateSharingTabsText_();
      if (this.shareTabsFlyoutOpen) {
        this.updateFlyoutPosition_();
      }
    }
    this.updateScrollable_();
  }

  private manageShareTabsInitialFocus_(
      changedProperties: PropertyValues<this>) {
    // Manually manage the initial keyboard focus for the "Share Tabs" menu
    // item. Because `tabSuggestions` are fetched asynchronously, the
    // `#shareTabsTrigger` button may not exist in the DOM at the exact moment
    // the menu is opened. This causes the underlying <cr-action-menu> to
    // incorrectly assign the initial focus to the next available item. To fix
    // this, we reclaim the focus once the tab data arrives and the DOM is
    // updated.
    if (changedProperties.has('tabSuggestions')) {
      const isNowPopulated =
          this.tabSuggestions && this.tabSuggestions.length > 0;

      if (isNowPopulated && this.open) {
        requestAnimationFrame(() => {
          const triggerBtn =
              this.shadowRoot.querySelector<HTMLElement>('#shareTabsTrigger');
          if (triggerBtn) {
            triggerBtn.focus();
          }
        });
      }
    }
  }

  private updateSharingTabsText_() {
    const restoredCount = (this.aimThreadRestoredTabs?.length > 0) ?
        this.aimThreadRestoredTabs.length :
        0;
    const totalTabs = this.selectedTabIds.size + restoredCount;
    if (!this.contextManagementInComposeboxEnabled || totalTabs === 0) {
      this.sharingTabsText_ = this.i18n('shareTabs');
      return;
    }

    MojoPluralStringProxy.getInstance()
        .getPluralString('sharingTabs', totalTabs)
        .then((s: string) => {
          this.sharingTabsText_ = s;
        });
  }

  private isItemDisabled_<T>(item: T, disabledItems: T[]|undefined): boolean {
    if (!this.inputState || !disabledItems) {
      return true;
    }
    return disabledItems.includes(item);
  }

  protected isToolDisabled_(tool: number): boolean {
    if (this.isToolActive_(tool)) {
      return false;
    }
    return this.isItemDisabled_(tool, this.inputState?.disabledTools);
  }

  protected isToolActive_(tool: number): boolean {
    if (!this.inputState) {
      return false;
    }
    return this.inputState.activeTool === tool;
  }

  protected isModelDisabled_(model: number): boolean {
    return this.isItemDisabled_(model, this.inputState?.disabledModels);
  }

  protected isModelActive_(model: number): boolean {
    if (!this.inputState) {
      return false;
    }
    return this.inputState.activeModel === model;
  }

  protected isTabSelected_(tabOrId: TabInfo|number): boolean {
    const tabId = typeof tabOrId === 'number' ? tabOrId : tabOrId.tabId;
    const isAimThreadRestored = this.contextManagementInComposeboxEnabled &&
        (this.aimThreadRestoredTabs || []).some(restoredTab => {
          if (typeof tabOrId === 'object') {
            return restoredTab.tabId === tabId &&
                restoredTab.url === tabOrId.url;
          }
          return restoredTab.tabId === tabId;
        });
    return this.selectedTabIds.has(tabId) || isAimThreadRestored;
  }

  protected getSubmittedTabIds_(): Set<number> {
    return new Set((this.aimThreadRestoredTabs || []).map(t => t.tabId));
  }

  // Takes any key, since the server can send tools that this client doesn't
  // know.
  protected getToolLabel_(tool: number): string {
    if (this.inputState) {
      const config = this.inputState.toolConfigs.find(c => c.tool === tool);
      if (config && config.menuLabel) {
        return config.menuLabel;
      }
    }
    switch (tool) {
      case ToolMode.kDeepSearch:
        return this.i18n('deepSearch');
      case ToolMode.kImageGen:
        return this.i18n('createImages');
      case ToolMode.kCanvas:
        return this.i18n('canvas');
      default:
        return '';
    }
  }

  protected getModelLabel_(model: number): string {
    if (this.inputState) {
      const config = this.inputState.modelConfigs.find(c => c.model === model);
      if (config && config.menuLabel) {
        return config.menuLabel;
      }
    }
    switch (model) {
      case ModelMode.kGeminiProAutoroute:
        return this.i18n('geminiModelAuto');
      case ModelMode.kGeminiPro:
        return this.i18n('geminiModelThinking');
      default:
        return '';
    }
  }

  protected getToolTooltip_(tool: number): string {
    if (!this.contextMenuTooltipsEnabled) {
      return '';
    }
    if (this.inputState) {
      const config = this.inputState.toolConfigs.find(c => c.tool === tool);
      if (config && config.menuTooltip) {
        return config.menuTooltip;
      }
    }
    return '';
  }

  protected getModelTooltip_(model: number): string {
    if (!this.contextMenuTooltipsEnabled) {
      return '';
    }
    if (this.inputState) {
      const config = this.inputState.modelConfigs.find(c => c.model === model);
      if (config && config.menuTooltip) {
        return config.menuTooltip;
      }
    }
    return '';
  }

  protected getShareTabsTooltip_(): string {
    if (!this.contextMenuTooltipsEnabled) {
      return '';
    }
    return this.getSelectedTabs_().length > 0 ?
        this.i18n('sharingTabsWithGoogle') :
        this.i18n('addOpenTabsToAskAnything');
  }

  protected getToolHeader_(): string {
    if (this.inputState && this.inputState.toolsSectionConfig) {
      return this.inputState.toolsSectionConfig.header;
    }
    return '';
  }

  protected getModelHeader_(): string {
    if (this.inputState && this.inputState.modelSectionConfig) {
      return this.inputState.modelSectionConfig.header;
    }
    return '';
  }

  protected getInputTypeLabel_(inputType: InputType): string {
    if (this.inputState && this.inputState.inputTypeConfigs) {
      const config =
          this.inputState.inputTypeConfigs.find(c => c.inputType === inputType);
      if (config && config.menuLabel) {
        return config.menuLabel;
      }
    }
    switch (inputType) {
      case InputType.kBrowserTab:
        return this.i18n('addTab');
      case InputType.kLensImage:
        return this.i18n('addImage');
      case InputType.kLensFile:
        return this.i18n('uploadFile');
      case InputType.kDrive:
        return this.i18n('addDriveFile');
      case InputType.kUnspecified:
        return '';
      default:
        assertNotReachedCase(inputType);
    }
  }

  private isItemAllowed_<T>(item: T, allowedItems: T[]|undefined): boolean {
    if (!this.inputState || !allowedItems) {
      return false;
    }
    return allowedItems.includes(item);
  }

  protected isInputTypeAllowed_(...types: InputType[]): boolean {
    return types.some(
        type => this.isItemAllowed_(type, this.inputState?.allowedInputTypes));
  }

  private getMaxTotalInputs_(): number {
    if (this.inputState && this.inputState.maxTotalInputs > 0) {
      return this.inputState.maxTotalInputs;
    }
    return this.maxFileCount_;
  }

  protected isInputTypeDisabled_(inputType: InputType): boolean {
    const limitReached = this.fileNum >= this.getMaxTotalInputs_();
    if (this.inputState) {
      return limitReached ||
          (this.inputState.disabledInputTypes || []).includes(inputType);
    }
    return limitReached;
  }

  protected isShareTabsTriggerDisabled_(): boolean {
    return this.selectedTabIds.size === 0 &&
        (this.inputState?.disabledInputTypes ||
         []).includes(InputType.kBrowserTab);
  }

  // Checks if a tab item in the context menu should be disabled.
  protected isTabDisabled_(tab: TabInfo): boolean {
    const isRestored = this.contextManagementInComposeboxEnabled &&
        (this.aimThreadRestoredTabs || []).some(restoredTab => {
          return restoredTab.tabId === tab.tabId && restoredTab.url === tab.url;
        });
    if (isRestored) {
      if (this.enableTabDeselection_ && this.isTabSelected_(tab)) {
        return false;
      }
      return true;
    }

    // Tabs selected in the current turn must remain enabled for deselection.
    const isCurrentlySelected = this.selectedTabIds.has(tab.tabId);
    if (isCurrentlySelected) {
      return false;
    }

    if (this.isInputTypeDisabled_(InputType.kBrowserTab)) {
      return true;
    }

    const totalSelected = this.nonTabFileNum + this.selectedTabIds.size +
        (this.contextManagementInComposeboxEnabled ?
             (this.aimThreadRestoredTabs || []).length :
             0);
    // Disable unselected tabs only when the total selected count reaches the
    // limit.
    return totalSelected >= this.getMaxTotalInputs_();
  }

  protected getSelectedTabs_(): TabInfo[] {
    // Get the selected tab IDs from the `selectedTabIds` map and
    // `aimThreadRestoredTabs`. Because of how maps work in JS, the order when
    // converting to an array is least recently added to most recently added.
    const suggestionsMap =
        new Map(this.tabSuggestions.map(tab => [tab.tabId, tab]));
    const allSelectedIds = [
      ...this.selectedTabIds.keys(),
    ];

    // Get selected tabs in the order they were added. But because the selected
    // IDs lists have tabIds, and not the TabInfo, convert them back to an array
    // of non-empty TabInfos. Then, reverse it to get most recent item first so
    // its favicon is always leftmost.
    const activeRestoredTabs = allSelectedIds.map(id => suggestionsMap.get(id))
                                   .filter((tab): tab is TabInfo => !!tab)
                                   .reverse();
    const reversedRestored = this.contextManagementInComposeboxEnabled ?
        [...(this.aimThreadRestoredTabs || [])].reverse() :
        [];

    return activeRestoredTabs.concat(reversedRestored);
  }

  // The single tab menu item mirrors the tab the backend reports as most
  // recent, the current tab in the side panel, or the most recently active tab
  // on the NTP. Returns its index in `tabSuggestions`, or -1 if the arm is
  // disabled or the tab is not among the suggestions.
  private computeSingleTabIndex_(): number {
    if (!this.singleTabMenuItemEnabled_ || this.recentTabId === null) {
      return -1;
    }
    return this.tabSuggestions.findIndex(tab => tab.tabId === this.recentTabId);
  }

  // Whether to render the single tab menu item. `singleTab_` is null when the
  // arm is disabled; the row is also hidden while Smart Tab Sharing is active,
  // since the STS toggle replaces the manual tab section.
  protected shouldShowSingleTabItem_(): boolean {
    return this.singleTab_ !== null &&
        !(this.smartTabSharingVisible && this.smartTabSharingActive);
  }

  protected onSmartTabSharingItemClick_() {
    this.toggleSmartTabSharing_();
    this.$.menu.close();
  }

  private toggleSmartTabSharing_() {
    this.fire('smart-tab-sharing-active-changed', {
      active: !this.smartTabSharingActive,
    });
  }

  setSmartTabSharingToggle(active: boolean) {
    this.fire('smart-tab-sharing-active-changed', {active});
  }

  protected onTabClick_(e: Event) {
    e.stopPropagation();

    const tabElement = e.currentTarget as HTMLButtonElement;
    const singleTabType = tabElement.id === 'singleTabItem' ?
        (this.isSidePanel ? SingleTabType.CURRENT_TAB :
                            SingleTabType.RECENT_TAB) :
        undefined;
    const tabInfo = this.tabSuggestions[Number(tabElement.dataset['index'])];

    assert(tabInfo);

    if (!this.closeMenuOnSelect_) {
      // First tab takes ~1000ms to be added. During this time, ignore
      // `pointerLeave` events caused by adding the first tab.
      this.pendingTabAddId_ = tabInfo.tabId;
      this.firstTabBeingAdded_ = true;
      WindowProxy.getInstance().setTimeout(() => {
        if (this.pendingTabAddId_ === tabInfo.tabId) {
          this.firstTabBeingAdded_ = false;
          this.pendingTabAddId_ = null;
          if (!this.pointerOverTrigger_ && !this.pointerOverFlyout_) {
            this.scheduleCloseTimer_();
          }
        }
      }, FIRST_TAB_DELAY * 5);
    }

    const isRestored = this.contextManagementInComposeboxEnabled &&
        (this.aimThreadRestoredTabs ||
         []).some(restoredTab => restoredTab.tabId === tabInfo.tabId);
    if (this.isTabSelected_(tabInfo.tabId)) {
      // Allow deselecting the tab if the explicit tab deselection feature is
      // enabled. If disabled, only newly-added (non-restored) tabs can be
      // deselected.
      if (this.enableTabDeselection_ || !isRestored) {
        if (singleTabType) {
          recordSingleTabMenuItemAction(
              singleTabType === SingleTabType.CURRENT_TAB ?
                  SingleTabMenuItemAction.CURRENT_TAB_DESELECTED :
                  SingleTabMenuItemAction.RECENT_TAB_DESELECTED,
              this.metricsSource_);
        }
        this.deleteTabContext_(tabInfo.tabId);
        return;
      }
    }
    if (singleTabType) {
      recordSingleTabMenuItemAction(
          singleTabType === SingleTabType.CURRENT_TAB ?
              SingleTabMenuItemAction.CURRENT_TAB_SELECTED :
              SingleTabMenuItemAction.RECENT_TAB_SELECTED,
          this.metricsSource_);
    }
    this.recordTabSelectedMetric_(tabInfo);
    this.addTabContext_(tabInfo, singleTabType);
    recordContextAdditionMethod(
        ComposeboxContextAddedMethod.CONTEXT_MENU, this.metricsSource_);
  }

  private recordTabSelectedMetric_(tabInfo: TabInfo) {
    if (this.contextManagementInComposeboxEnabled) {
      recordBoolean(
          'ContextualSearch.AddTabsFlyout.TabSelected.' + this.metricsSource_,
          true);
    }
    const surface = mapMetricsSourceToTabPickerSurface(this.metricsSource_);
    if (surface) {
      const hasActiveTab =
          this.tabSuggestions.some(tab => tab.showInCurrentTabChip);
      recordTabPickerTabSelected(
          surface, tabInfo.showInCurrentTabChip,
          this.tabSuggestions.findIndex(tab => tab.tabId === tabInfo.tabId),
          hasActiveTab);
    }
  }

  private maybeCloseMenuBasedOnEntrypoint_() {
    if ((this.closeMenuOnSelect_ && this.metricsSource_ === 'NewTabPage') ||
        this.metricsSource_ === 'Omnibox' || this.unboundedMenuEnabled ||
        this.metricsSource_ === 'OmniboxEverywhere') {
      this.$.menu.close();
    }
  }

  private deleteTabContext_(tabId: number) {
    this.fire('delete-tab-context', {tabId: tabId, fromUserAction: true});
    this.maybeCloseMenuBasedOnEntrypoint_();
  }

  private addTabContext_(tabInfo: TabInfo, singleTabType?: SingleTabType) {
    this.fire('add-tab-context', {
      id: tabInfo.tabId,
      title: tabInfo.title,
      url: tabInfo.url,
      delayUpload: false,
      origin: TabAttachmentSource.kContextMenu,
      singleTabType,
    });
    this.maybeCloseMenuBasedOnEntrypoint_();
  }

  private get hasTabSuggestions_(): boolean {
    return !!this.tabSuggestions && this.tabSuggestions.length > 0;
  }

  protected onShareTabsRowPointerenter_() {
    if (this.isShareTabsTriggerDisabled_()) {
      return;
    }
    if (!this.hasTabSuggestions_) {
      return;
    }
    recordBoolean(
        'ContextualSearch.AddTabsButton.Hovered.' + this.metricsSource_, true);
    this.pointerOverTrigger_ = true;
    this.cancelCloseTimer_();
    this.setShareTabsFlyoutOpen_(true);
    this.updateFlyoutPosition_();
  }

  protected onShareTabsRowPointerleave_() {
    if (!this.hasTabSuggestions_) {
      return;
    }
    this.pointerOverTrigger_ = false;
    if (this.firstTabBeingAdded_) {
      return;
    }
    this.scheduleCloseTimer_();
  }

  protected onShareTabsFlyoutPointerenter_() {
    if (!this.hasTabSuggestions_) {
      return;
    }
    // Do NOT reset firstTabBeingAdded_ here, it should only be reset by timers.
    this.pointerOverFlyout_ = true;
    this.cancelCloseTimer_();
  }

  protected onShareTabsFlyoutPointerleave_() {
    if (!this.hasTabSuggestions_) {
      return;
    }
    this.pointerOverFlyout_ = false;
    if (this.firstTabBeingAdded_) {
      return;
    }
    this.scheduleCloseTimer_();
  }

  protected onShareTabsRowKeydown_(e: KeyboardEvent) {
    if (this.isShareTabsTriggerDisabled_()) {
      return;
    }
    if (e.key === 'ArrowRight' || e.key === 'Enter' || e.key === ' ') {
      if (!this.hasTabSuggestions_) {
        return;
      }
      e.preventDefault();
      e.stopPropagation();
      recordBoolean(
          'ContextualSearch.AddTabsButton.Clicked.' + this.metricsSource_,
          true);
      this.setShareTabsFlyoutOpen_(true);
      this.updateFlyoutPosition_();

      this.updateComplete.then(() => {
        const firstTabItem = this.shadowRoot.querySelector<HTMLElement>(
            '.share-tabs-flyout button.dropdown-item:not([disabled])');
        if (firstTabItem) {
          firstTabItem.focus();
        }
      });
    }
  }

  // For navigating the tab submenu once in the submenu.
  protected onShareTabsFlyoutKeydown_(e: KeyboardEvent) {
    if (e.key === 'ArrowLeft' || e.key === 'Escape') {
      e.preventDefault();
      e.stopPropagation();
      this.setShareTabsFlyoutOpen_(false);

      const row =
          this.shadowRoot.querySelector<HTMLElement>('#shareTabsTrigger');
      if (row) {
        row.focus();
      }
      return;
    }

    if (e.key === 'ArrowDown' || e.key === 'ArrowUp' || e.key === 'Tab') {
      const flyout =
          this.shadowRoot.querySelector<HTMLElement>('.share-tabs-flyout');
      if (!flyout) {
        return;
      }
      const items = Array.from(flyout.querySelectorAll<HTMLElement>(
          'button.dropdown-item:not([disabled])'));
      if (items.length === 0) {
        return;
      }

      e.preventDefault();
      e.stopPropagation();

      const focused = this.shadowRoot.activeElement as HTMLElement;
      const index = items.indexOf(focused);

      const next = e.key === 'ArrowDown' || (e.key === 'Tab' && !e.shiftKey);
      const numOptions = items.length;
      let nextIndex;
      if (index === -1) {
        nextIndex = next ? 0 : numOptions - 1;
      } else {
        const delta = next ? 1 : -1;
        nextIndex = (numOptions + index + delta) % numOptions;
      }
      items[nextIndex]?.focus();
    }
  }

  private isUnboundedDialog_(): boolean {
    return this.unboundedMenuEnabled &&
        this.$.menu.getDialog().hasAttribute('unbounded');
  }

  private updateFlyoutPosition_() {
    this.updateComplete.then(() => {
      const trigger =
          this.shadowRoot.querySelector<HTMLElement>('#shareTabsTrigger');
      const flyout =
          this.shadowRoot.querySelector<HTMLElement>('.share-tabs-flyout');
      if (!trigger || !flyout) {
        return;
      }

      if (this.shouldResetFlyoutScroll_) {
        // Reset scroll position to top when freshly opening the flyout so the
        // recent tabs list starts from the top.
        flyout.scrollTop = 0;
        requestAnimationFrame(() => {
          if (flyout) {
            flyout.scrollTop = 0;
          }
        });
        this.shouldResetFlyoutScroll_ = false;
      }

      const triggerRect = trigger.getBoundingClientRect();
      const flyoutWidth = flyout.offsetWidth || DEFAULT_FLYOUT_WIDTH_PX;
      const viewport = this.getViewport_();
      const viewportWidth = viewport.right;
      const availLeft =
          (window.screen as Screen & {availLeft?: number}).availLeft ?? 0;
      const availTop =
          (window.screen as Screen & {availTop?: number}).availTop ?? 0;
      const screenOrigin = this.getScreenOrigin_();
      const spaceRight = this.unboundedMenuEnabled ?
          (availLeft + window.screen.availWidth -
           (screenOrigin.x + triggerRect.right)) :
          (viewportWidth - triggerRect.right);
      const spaceLeft = this.unboundedMenuEnabled ?
          (screenOrigin.x + triggerRect.left - availLeft) :
          (triggerRect.left - viewport.left);

      if (flyoutWidth + SHARE_TABS_FLYOUT_GAP_PX <= spaceRight) {
        this.shareTabsFlyoutPosition_ = 'right';
      } else if (spaceLeft >= flyoutWidth + SHARE_TABS_FLYOUT_GAP_PX) {
        this.shareTabsFlyoutPosition_ = 'left';
      } else {
        this.shareTabsFlyoutPosition_ = 'bottom';
      }

      flyout.setAttribute('data-position', this.shareTabsFlyoutPosition_);

      // In unbounded mode, the dialog uses a flex container to expand around
      // both menu cards. Align the top of the flyout row with the trigger
      // item using margin-top relative to the main menu card, and set
      // data-flyout-position to drive the flex-direction.
      if (this.unboundedMenuEnabled) {
        const wrapper =
            this.shadowRoot.querySelector<HTMLElement>('.menu-outer-wrapper');
        if (wrapper) {
          wrapper.setAttribute(
              'data-flyout-position', this.shareTabsFlyoutPosition_);
        }

        if (this.shareTabsFlyoutPosition_ !== 'bottom') {
          const card =
              this.shadowRoot.querySelector<HTMLElement>('.main-menu-card');
          const offsetTop = (trigger && card) ?
              Math.max(
                  0,
                  trigger.getBoundingClientRect().top -
                      card.getBoundingClientRect().top) :
              Math.max(0, trigger.offsetTop);
          flyout.style.marginTop = `${offsetTop}px`;
        } else {
          flyout.style.marginTop = '0px';
        }
      }

      let flyoutIndent = 0;
      if (this.shareTabsFlyoutPosition_ === 'bottom') {
        const rtl = getComputedStyle(this).direction === 'rtl';
        const isUnbounded = this.isUnboundedDialog_();
        if (rtl) {
          const rightAnchor = isUnbounded ?
              (screenOrigin.x + triggerRect.right - availLeft) :
              (triggerRect.right - viewport.left);
          const maxRight = rightAnchor - flyoutWidth - VIEWPORT_BUFFER_PX;
          flyoutIndent =
              Math.max(0, Math.min(SHARE_TABS_FLYOUT_INDENT_PX, maxRight));
        } else {
          const availableRight = isUnbounded ?
              (availLeft + window.screen.availWidth -
               (screenOrigin.x + triggerRect.left)) :
              (viewportWidth - triggerRect.left);
          const maxLeft = availableRight - flyoutWidth - VIEWPORT_BUFFER_PX;
          flyoutIndent =
              Math.max(0, Math.min(SHARE_TABS_FLYOUT_INDENT_PX, maxLeft));
        }
      }
      flyout.style.setProperty(
          '--share-tabs-flyout-indent', `${flyoutIndent}px`);

      let flyoutTop = triggerRect.top;
      if (this.shareTabsFlyoutPosition_ === 'bottom') {
        flyoutTop = triggerRect.bottom + SHARE_TABS_FLYOUT_GAP_PX;
      }

      const spaceBelow = this.unboundedMenuEnabled ?
          (availTop + window.screen.availHeight -
           (screenOrigin.y + flyoutTop)) :
          (viewport.bottom - flyoutTop);
      const maxFlyoutHeight = Math.max(
          MIN_MENU_HEIGHT_PX,
          Math.min(
              SHARE_TABS_FLYOUT_MAX_HEIGHT_PX,
              spaceBelow - VIEWPORT_BUFFER_PX));
      flyout.style.maxHeight = `${maxFlyoutHeight}px`;
    });
  }

  private scheduleCloseTimer_() {
    this.cancelCloseTimer_();
    this.closeTimer_ = WindowProxy.getInstance().setTimeout(() => {
      this.closeTimer_ = null;
      if (!this.pointerOverTrigger_ && !this.pointerOverFlyout_) {
        this.setShareTabsFlyoutOpen_(false);
      }
    }, SHARE_TABS_FLYOUT_CLOSE_DELAY_MS);
  }

  private cancelCloseTimer_() {
    if (this.closeTimer_ !== null) {
      WindowProxy.getInstance().clearTimeout(this.closeTimer_);
      this.closeTimer_ = null;
    }
  }

  private resetShareTabsFlyout_() {
    this.cancelCloseTimer_();
    this.pointerOverTrigger_ = false;
    this.pointerOverFlyout_ = false;
    this.shouldResetFlyoutScroll_ = true;
    this.setShareTabsFlyoutOpen_(false);

    const flyout =
        this.shadowRoot.querySelector<HTMLElement>('.share-tabs-flyout');
    if (flyout) {
      flyout.style.maxHeight = '';
      flyout.style.removeProperty('--share-tabs-flyout-indent');
    }
  }

  private updateScrollable_() {
    if (this.unboundedMenuEnabled) {
      return;
    }
    this.updateComplete.then(() => {
      const dialog = this.$.menu.getDialog();
      if (this.open && dialog) {
        const isScrollable = dialog.scrollHeight > dialog.offsetHeight;
        this.$.menu.toggleAttribute('scrollable', isScrollable);
      }
    });
  }

  protected onTabPointerenter_(e: Event) {
    if (!this.tabPreviewsEnabled_) {
      return;
    }

    const tabElement = e.currentTarget as HTMLElement;
    const tabInfo = this.tabSuggestions[Number(tabElement.dataset['index'])];
    assert(tabInfo);

    // Clear the preview URL before fetching the new one to make sure an old
    // or incorrect preview doesn't show while the new one is loading.
    this.tabPreviewUrl_ = '';
    this.fire('get-tab-preview', {
      tabId: tabInfo.tabId,
      onPreviewFetched: (previewDataUrl: string) => {
        this.tabPreviewUrl_ = previewDataUrl;
      },
    });
  }

  protected shouldShowTabPreview_(): boolean {
    return this.tabPreviewsEnabled_ && this.tabPreviewUrl_ !== '';
  }

  protected onImageUploadClick_() {
    this.fire('open-image-upload');
    this.$.menu.close();
  }

  protected onDriveUploadClick_() {
    this.fire('open-drive-upload');
    this.$.menu.close();
  }

  protected onFileUploadClick_() {
    this.fire('open-file-upload');
    this.$.menu.close();
  }

  protected onToolClick_(e: Event) {
    const toolMode = Number((e.currentTarget as HTMLElement).dataset['mode']);
    this.fire('tool-click', {toolMode});
    this.$.menu.close();
  }

  protected onModelClick_(e: Event) {
    const button = e.currentTarget as HTMLElement;
    const model = Number(button.dataset['model']);
    this.fire('model-click', {model});
    this.$.menu.close();
  }

  protected onMenuClose_() {
    if (this.repositionFocusRafId_ !== null) {
      cancelAnimationFrame(this.repositionFocusRafId_);
      this.repositionFocusRafId_ = null;
    }
    window.removeEventListener('blur', this.onWindowBlur_);
    if (this.layoutResizeObserver_) {
      this.layoutResizeObserver_.disconnect();
      this.layoutResizeObserver_ = null;
    }
    this.lastConfig_ = undefined;
    this.resetShareTabsFlyout_();
    this.$.menu.style.removeProperty('--contextual-menu-max-height');
    this.wasShareTabsTriggerShown_ = false;
    this.wasShareTabsFlyoutOpen_ = false;
    this.wasSmartTabSharingOptionShown_ = false;
    this.isOpen_ = false;
    this.fire('close');
  }

  protected getIconForToolMode_(mode: number): string|undefined {
    if (getLoadTimeBoolean('useSearchboxConfigIconIds', false)) {
      const config = this.inputState?.toolConfigs.find(c => c.tool === mode);
      return `searchbox_config:${config ? config.icon : 0}`;
    }
    // Fallback to legacy hardcoded tool mapping if flag is disabled.
    return this.supportedTools_.get(mode)?.icon;
  }

  protected getIconForModelMode_(mode: number): string|undefined {
    if (getLoadTimeBoolean('useSearchboxConfigIconIds', false) &&
        this.inputState) {
      const config = this.inputState.modelConfigs.find(c => c.model === mode);
      if (config && config.icon) {
        return `searchbox_config:${config.icon}`;
      }
    }
    // Fallback to legacy hardcoded model mapping if flag is disabled or no icon
    // is specified in config.
    switch (mode) {
      case ModelMode.kGeminiRegular:
        return 'composebox:acute';
      case ModelMode.kGeminiProAutoroute:
        return 'composebox:autorenew';
      case ModelMode.kGeminiPro:
      case ModelMode.kGeminiProNoGenUi:
        return 'composebox:timer';
      case ModelMode.kGeminiFlashLatest:
        return 'composebox:bolt';
      default:
        return undefined;
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'cr-composebox-contextual-action-menu': ContextualActionMenuElement;
  }
}

customElements.define(
    ContextualActionMenuElement.is, ContextualActionMenuElement);
