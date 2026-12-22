// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './toolbar_chip_button.js';
import '/shared/icon_from_table.js';

import {assertNotReachedCase} from '//resources/js/assert.js';
import {TrackedElementManager} from '//resources/js/tracked_element/tracked_element_manager.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {BUTTON_RIGHT, getContextMenuPosition, getContextMenuSourceType, HighlightTracker} from '/shared/toolbar_button.js';
import type {OverflowMenuItem} from '/shared/toolbar_ui_api.mojom-webui.js';
import {ContextMenuType, DownloadProgressRingStatus, PinnedToolbarAction, PinnedToolbarActionEngagedIndicatorStyle} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';
import type {PinnedToolbarActionState} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';

import {BrowserProxyImpl} from './browser_proxy.js';
import type {BrowserProxy} from './browser_proxy.js';
import {OverflowableToolbarActionMixin} from './overflowable_toolbar_action_mixin.js';
import {getCss} from './pinned_toolbar_action.css.js';
import {getHtml} from './pinned_toolbar_action.html.js';
import {ToolbarActionMixin} from './toolbar_action_mixin.js';
import type {ToolbarChipButtonElement} from './toolbar_chip_button.js';

const initialState: PinnedToolbarActionState = {
  action: PinnedToolbarAction.kUnspecified,
  isActive: false,
  enabled: true,
  reorderable: false,
  activated: false,
  engagedIndicatorStyle: PinnedToolbarActionEngagedIndicatorStyle.kUnderline,
  tooltip: '',
  accessibilityText: '',
  elementId: null,
  icon: {handleId: 0n},
  progressRing: null,
  badgeNumber: null,
  iconSizeDelta: 0,
  isContextMenuVisible: false,
  isShowingBubble: false,
};

const PinnedToolbarActionElementBase = OverflowableToolbarActionMixin(
    ToolbarActionMixin(CrLitElement, initialState));

export interface PinnedToolbarActionElement {
  $: {
    button: ToolbarChipButtonElement,
  };
}

export class PinnedToolbarActionElement extends PinnedToolbarActionElementBase {
  static get is() {
    return 'pinned-toolbar-action';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  override getOverflowMenuItem(): OverflowMenuItem {
    return {
      id: {
        pinnedAction: this.state.action,
      },
      isEnabled: this.state.enabled,
    };
  }

  override getOverflowedElementId(): string|undefined {
    return this.getElementId(this.state);
  }

  static override get properties() {
    return {
      poppedOut: {type: Boolean},
    };
  }

  accessor poppedOut: boolean = false;

  // Tracks whether this action's context menu is showing.
  contextMenuTracker: HighlightTracker = new HighlightTracker(BUTTON_RIGHT);
  // Tracks whether this action is showing a bubble (even if anchored
  // elsewhere, such as the avatar pill).
  bubbleTracker: HighlightTracker = new HighlightTracker();

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('state') ||
        changedProperties.has('trackedHighlighted')) {
      this.contextMenuTracker.onHighlightChanged(
          this.state.isContextMenuVisible);
      this.bubbleTracker.onHighlightChanged(this.state.isShowingBubble);
      // Highlighted actions, i.e. ones with an open side panel or with a
      // context menu or bubble anchored to them, may not be hidden due to
      // overflow.
      this.preventOverflow = this.isHighlighted_();
    }
  }

  private get browserProxy_(): BrowserProxy {
    return BrowserProxyImpl.getInstance();
  }

  override getElementId(state: PinnedToolbarActionState): string|undefined {
    return state.elementId ?? undefined;
  }

  protected onPointerdown_(e: PointerEvent) {
    this.highlightTracker.onPointerdown(e);
    this.bubbleTracker.onPointerdown(e);
    this.contextMenuTracker.onPointerdown(e);
  }

  protected onActionClick_(e: PointerEvent) {
    const skipForHighlight = this.highlightTracker.shouldSkipClick(e);
    const skipForBubble = this.bubbleTracker.shouldSkipClick(e);
    if (!skipForHighlight && !skipForBubble) {
      TrackedElementManager.getInstance().notifyElementActivated(this);
      this.browserProxy_.toolbarUIHandler.invokePinnedToolbarAction(
          this.state.action);
    }
  }

  /**
   * Returns the value of the progress ring's `status` attribute, or undefined
   * if no ring should be drawn.
   */
  protected getProgressRingStatus_(): string|undefined {
    switch (this.state.progressRing?.status) {
      case DownloadProgressRingStatus.kDormant:
        return 'dormant';
      case DownloadProgressRingStatus.kScanning:
        return 'scanning';
      case DownloadProgressRingStatus.kDownloading:
        return 'downloading';
      default:
        return undefined;
    }
  }

  /**
   * Returns the portion of the ring to fill in. The ring's circles declare
   * `pathLength="100"`, so the dash lengths are in percent. Only applies to
   * determinate (downloading) rings; the scanning and dormant dash patterns
   * are set in CSS.
   */
  protected getProgressRingFillStyle_(): string|undefined {
    const progressRing = this.state.progressRing;
    if (!progressRing ||
        progressRing.status !== DownloadProgressRingStatus.kDownloading ||
        progressRing.progressPercentage === null ||
        progressRing.progressPercentage === undefined) {
      return undefined;
    }
    const percentage =
        Math.max(0, Math.min(100, progressRing.progressPercentage));
    return `stroke-dasharray: ${percentage} 100;`;
  }

  /**
   * Returns the text to display in the badge, or undefined if no badge should
   * be drawn.
   */
  protected getBadgeText_(): string|undefined {
    if (!this.state.badgeNumber) {
      return undefined;
    }
    if (this.state.badgeNumber > 9) {
      return '9+';
    }
    return this.state.badgeNumber.toString();
  }

  protected isDormant_(): boolean {
    return this.state.progressRing?.status ===
        DownloadProgressRingStatus.kDormant;
  }

  protected showUnderlineIndicator_(): boolean {
    return this.state.activated &&
        this.state.engagedIndicatorStyle ===
        PinnedToolbarActionEngagedIndicatorStyle.kUnderline;
  }

  protected showCircleHighlight_(): boolean {
    return this.state.activated &&
        this.state.engagedIndicatorStyle ===
        PinnedToolbarActionEngagedIndicatorStyle.kCircleHighlight &&
        !this.isHighlighted_();
  }

  /**
   * Whether the button should appear highlighted: the action is active (e.g.
   * its side panel is open), or its context menu or a bubble is anchored to
   * it. Matches the ink drop highlight of native PinnedActionToolbarButton.
   */
  protected isHighlighted_(): boolean {
    return this.state.isActive || this.state.isContextMenuVisible ||
        this.trackedHighlighted;
  }

  /**
   * Returns the inline style that shrinks the icon by the action's icon size
   * delta, matching native PinnedActionToolbarButton::GetIconSize(), or
   * undefined if the icon should be drawn at the default size.
   */
  protected getIconStyle_(): string|undefined {
    if (!this.state.iconSizeDelta) {
      return undefined;
    }
    return `--pinned-toolbar-action-icon-size-delta: ${
        this.state.iconSizeDelta}px;`;
  }

  private getContextMenuType_(): ContextMenuType {
    switch (this.state.action) {
      case PinnedToolbarAction.kNewIncognitoWindow:
        return ContextMenuType.kPinnedActionNewIncognitoWindow;
      case PinnedToolbarAction.kShowPasswordsBubbleOrPage:
        return ContextMenuType.kPinnedActionShowPasswordsBubbleOrPage;
      case PinnedToolbarAction.kShowPaymentsBubbleOrPage:
        return ContextMenuType.kPinnedActionShowPaymentsBubbleOrPage;
      case PinnedToolbarAction.kShowAddressesBubbleOrPage:
        return ContextMenuType.kPinnedActionShowAddressesBubbleOrPage;
      case PinnedToolbarAction.kSidePanelShowBookmarks:
        return ContextMenuType.kPinnedActionSidePanelShowBookmarks;
      case PinnedToolbarAction.kSidePanelShowReadingList:
        return ContextMenuType.kPinnedActionSidePanelShowReadingList;
      case PinnedToolbarAction.kSidePanelShowHistoryCluster:
        return ContextMenuType.kPinnedActionSidePanelShowHistoryCluster;
      case PinnedToolbarAction.kShowDownloads:
        return ContextMenuType.kPinnedActionShowDownloads;
      case PinnedToolbarAction.kClearBrowsingData:
        return ContextMenuType.kPinnedActionClearBrowsingData;
      case PinnedToolbarAction.kPrint:
        return ContextMenuType.kPinnedActionPrint;
      case PinnedToolbarAction.kSidePanelShowLensOverlayResults:
        return ContextMenuType.kPinnedActionSidePanelShowLensOverlayResults;
      case PinnedToolbarAction.kShowTranslate:
        return ContextMenuType.kPinnedActionShowTranslate;
      case PinnedToolbarAction.kQrCodeGenerator:
        return ContextMenuType.kPinnedActionQrCodeGenerator;
      case PinnedToolbarAction.kRouteMedia:
        return ContextMenuType.kPinnedActionRouteMedia;
      case PinnedToolbarAction.kSidePanelShowReadAnything:
        return ContextMenuType.kPinnedActionSidePanelShowReadAnything;
      case PinnedToolbarAction.kCopyUrl:
        return ContextMenuType.kPinnedActionCopyUrl;
      case PinnedToolbarAction.kSendTabToSelf:
        return ContextMenuType.kPinnedActionSendTabToSelf;
      case PinnedToolbarAction.kTaskManager:
        return ContextMenuType.kPinnedActionTaskManager;
      case PinnedToolbarAction.kDevTools:
        return ContextMenuType.kPinnedActionDevTools;
      case PinnedToolbarAction.kTabSearch:
        return ContextMenuType.kPinnedActionTabSearch;
      case PinnedToolbarAction.kSidePanelShowContextualTasks:
        return ContextMenuType.kPinnedActionSidePanelShowContextualTasks;
      case PinnedToolbarAction.kSidePanelShowLens:
        return ContextMenuType.kPinnedActionSidePanelShowLens;
      case PinnedToolbarAction.kSidePanelShowAboutThisSite:
        return ContextMenuType.kPinnedActionSidePanelShowAboutThisSite;
      case PinnedToolbarAction.kSidePanelShowCustomizeChrome:
        return ContextMenuType.kPinnedActionSidePanelShowCustomizeChrome;
      case PinnedToolbarAction.kSidePanelShowShoppingInsights:
        return ContextMenuType.kPinnedActionSidePanelShowShoppingInsights;
      case PinnedToolbarAction.kSidePanelShowMerchantTrust:
        return ContextMenuType.kPinnedActionSidePanelShowMerchantTrust;
      case PinnedToolbarAction.kShowAiOverlayDialog:
        return ContextMenuType.kPinnedActionShowAiOverlayDialog;
      case PinnedToolbarAction.kTtcToolbar:
        return ContextMenuType.kPinnedActionTtcToolbar;
      case PinnedToolbarAction.kGlicSmartSelectionToolbar:
        return ContextMenuType.kPinnedActionGlicSmartSelection;
      case PinnedToolbarAction.kShowChromeLabs:
        return ContextMenuType.kPinnedActionShowChromeLabs;
      case PinnedToolbarAction.kSidePanelShowGlic:
        return ContextMenuType.kPinnedActionSidePanelShowGlic;
      case PinnedToolbarAction.kSidePanelShowTabsFromOtherDevices:
        return ContextMenuType.kPinnedActionSidePanelShowTabsFromOtherDevices;
      case PinnedToolbarAction.kUnspecified:
      case PinnedToolbarAction.kDivider:
        return ContextMenuType.kUnspecified;
      default:
        assertNotReachedCase(this.state.action);
    }
  }

  protected getTooltip_(): string {
    return this.adjustTooltipForHelpBubble(this.state.tooltip);
  }

  override getMimeType() {
    return 'application/x-webui-pinned-action';
  }

  override getItemId() {
    return this.state.action.toString();
  }

  override isDraggable() {
    return this.state.enabled && this.state.reorderable && !this.poppedOut &&
        this.state.action !== PinnedToolbarAction.kDivider;
  }

  override moveItemBy(delta: number) {
    this.browserProxy_.toolbarUIHandler.movePinnedToolbarActionBy(
        this.state.action, delta);
  }

  protected onContextmenu_(e: PointerEvent) {
    e.preventDefault();
    if (this.contextMenuTracker.shouldSkipClick(e)) {
      return;
    }
    const type = this.getContextMenuType_();
    if (type !== ContextMenuType.kUnspecified) {
      this.browserProxy_.toolbarUIHandler.showContextMenu(
          type, getContextMenuPosition(this), getContextMenuSourceType(e),
          /*showMenuToken=*/ null);
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'pinned-toolbar-action': PinnedToolbarActionElement;
  }
}

customElements.define(
    PinnedToolbarActionElement.is, PinnedToolbarActionElement);
