// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import '//resources/cr_elements/cr_link_row/cr_link_row.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/cr_toggle/cr_toggle.js';
import '//resources/cr_elements/cr_lazy_render/cr_lazy_render_lit.js';
import '//resources/cr_components/help_bubble/new_badge.js';

import type {CrActionMenuElement} from '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrLazyRenderLitElement} from '//resources/cr_elements/cr_lazy_render/cr_lazy_render_lit.js';
import {WebUiListenerMixinLit} from '//resources/cr_elements/web_ui_listener_mixin_lit.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement, nothing} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';

import type {VisualBrowserProxy} from '../app/visual_browser_proxy.js';
import {VisualBrowserProxyImpl} from '../app/visual_browser_proxy.js';
import type {ContentBrowserProxy} from '../content/content_browser_proxy.js';
import {ContentBrowserProxyImpl} from '../content/content_browser_proxy.js';
import {SettingsOption, ToolbarEvent} from '../content/read_anything_types.js';
import {openMenu} from '../shared/common.js';
import {isActivationKey, isBackwardArrow, isForwardArrow, isVerticalArrow} from '../shared/keyboard_util.js';
import {ReadAnythingSettingsAction} from '../shared/metrics_browser_proxy.js';
import {ReadAnythingLogger} from '../shared/read_anything_logger.js';

import {SettingsItemType} from './menu_util.js';
import type {SettingsItem} from './menu_util.js';
import {getCss} from './settings_menu.css.js';
import {getHtml} from './settings_menu.html.js';

// Delay, in ms, between when menus are selected or moused over and the menu
// appears. It mirrors the value in ui/views/controls/menu/menu_config.h
export const MENU_SHOW_DELAY_MS = 400;
// Delay, in ms, between when a submenu is shown and when hovering should
// trigger opening another submenu. This is used to prevent accidental
// opens of submenus.
export const SUBMENU_SHOW_DELAY_MS = 800;

const MENU_ITEM_DATA: Record<SettingsOption, SettingsItem> = {
  [SettingsOption.APPEARANCE]: {
    id: SettingsOption.APPEARANCE,
    icon: 'read-anything:appearance',
    title: 'appearanceTitle',
    itemType: SettingsItemType.MENU,
  },
  [SettingsOption.AUDIO]: {
    id: SettingsOption.AUDIO,
    icon: 'read-anything:volume-up',
    title: 'audioTitle',
    itemType: SettingsItemType.MENU,
  },
  [SettingsOption.COLOR]: {
    id: SettingsOption.COLOR,
    icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'read-anything:palette' :
        'read-anything:color-old',
    title: 'themeTitle',
    itemType: SettingsItemType.MENU,
  },
  [SettingsOption.FONT]: {
    id: SettingsOption.FONT,
    icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'read-anything:font-download' :
        'read-anything:font-old',
    title: 'fontNameTitle',
    itemType: SettingsItemType.MENU,
  },
  [SettingsOption.FONT_SIZE]: {
    id: SettingsOption.FONT_SIZE,
    icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'read-anything:format-size' :
        'read-anything:font-size-old',
    title: 'fontSizeTitle',
    itemType: SettingsItemType.MENU,
  },
  [SettingsOption.IMAGES]: {
    id: SettingsOption.IMAGES,
    icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'read-anything:image' :
        'read-anything:images-enabled-old',
    title: 'imagesLabel',
    itemType: SettingsItemType.TOGGLE,
  },
  [SettingsOption.LINKS]: {
    id: SettingsOption.LINKS,
    icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'read-anything:link' :
        'read-anything:links-enabled-old',
    title: 'linksLabel',
    itemType: SettingsItemType.TOGGLE,
    showSeparator: true,
  },
  [SettingsOption.MEDIA]: {
    id: SettingsOption.MEDIA,
    icon: 'read-anything:animated-images',
    title: 'mediaTitle',
    itemType: SettingsItemType.MENU,
  },
  [SettingsOption.LINE_SPACING]: {
    id: SettingsOption.LINE_SPACING,
    icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'read-anything:format-line-spacing' :
        'read-anything:line-spacing-old',
    title: 'lineSpacingTitle',
    itemType: SettingsItemType.MENU,
  },
  [SettingsOption.LETTER_SPACING]: {
    id: SettingsOption.LETTER_SPACING,
    icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'read-anything:format-letter-spacing-2' :
        'read-anything:letter-spacing-old',
    title: 'letterSpacingTitle',
    itemType: SettingsItemType.MENU,
  },
  [SettingsOption.LINE_FOCUS]: {
    id: SettingsOption.LINE_FOCUS,
    icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'read-anything:wb-incandescent' :
        'read-anything:line-focus-old',
    title: 'lineFocusLabel',
    itemType: SettingsItemType.MENU,
    showBadge: false,
  },
  [SettingsOption.PINNED_TO_TOOLBAR]: {
    id: SettingsOption.PINNED_TO_TOOLBAR,
    icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'read-anything:keep' :
        'read-anything:pin-old',
    title: 'pinLabel',
    itemType: SettingsItemType.TOGGLE,
  },
  [SettingsOption.PRESENTATION]: {
    id: SettingsOption.PRESENTATION,
    icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'read-anything:fullscreen' :
        'read-anything:view-old',
    title: 'viewLabel',
    itemType: SettingsItemType.MENU,
  },
  [SettingsOption.TEXT]: {
    id: SettingsOption.TEXT,
    icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'read-anything:font-download' :
        'read-anything:font-old',
    title: 'textSettingsTitle',
    itemType: SettingsItemType.MENU,
  },
  [SettingsOption.TRANSLATION_REQUESTED]: {
    id: SettingsOption.TRANSLATION_REQUESTED,
    icon: 'read-anything:g-translate',
    title: 'translateLabel',
    itemType: SettingsItemType.ACTION,
  },
  [SettingsOption.SEND_FEEDBACK]: {
    id: SettingsOption.SEND_FEEDBACK,
    icon: 'read-anything:feedback',
    title: 'sendFeedbackLabel',
    itemType: SettingsItemType.ACTION,
  },
  [SettingsOption.VOICE_SELECTION]: {
    id: SettingsOption.VOICE_SELECTION,
    icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'read-anything:voice-selection' :
        'read-anything:voice-selection-old',
    title: 'voiceSelectionLabel',
    itemType: SettingsItemType.MENU,
  },
  [SettingsOption.VOICE_HIGHLIGHT]: {
    id: SettingsOption.VOICE_HIGHLIGHT,
    icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'read-anything:ink-highlighter-move' :
        'read-anything:highlight-on-old',
    title: 'voiceHighlightLabel',
    itemType: SettingsItemType.MENU,
  },
};

export const KEYBOARD_NAV_CLASS = 'keyboard-nav';

export interface SettingsMenuElement {
  $: {
    lazyMenu: CrLazyRenderLitElement<CrActionMenuElement>,
  };
}

const SettingsMenuElementBase = WebUiListenerMixinLit(CrLitElement);

export class SettingsMenuElement extends SettingsMenuElementBase {
  static get is() {
    return 'settings-menu';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      isImmersiveMode: {type: Boolean},
      isReadAnythingPinned: {type: Boolean},
      isSpeechActive: {type: Boolean},
      showLineFocusNewBadge: {type: Boolean},
      linksEnabled: {type: Boolean},
      imagesEnabled: {type: Boolean},
      currentOpenId_: {
        state: true,
        type: String,
      },
      options_: {type: Array},
    };
  }

  accessor isImmersiveMode: boolean = false;
  accessor isReadAnythingPinned: boolean = false;
  accessor isSpeechActive: boolean = false;
  accessor showLineFocusNewBadge: boolean = false;
  accessor linksEnabled: boolean = false;
  accessor imagesEnabled: boolean = false;

  protected accessor options_: SettingsItem[] = [];
  private accessor currentOpenId_: string|null = null;

  private interceptedEvents_: string[] =
      ['click', 'pointerdown', 'pointermove'];
  private openTimer_: number|null = null;
  private closeTimer_: number|null = null;
  // Used to prevent accidental triggers of other submenus after a submenu
  // has recently been opened.
  private lastMenuOpenTime_: number = 0;
  private lastPointerPosition_: {x: number, y: number}|null = null;
  private pointerEventCallback_: (e: Event) => void = () => {};
  private keyDownCallback_: (e: KeyboardEvent) => void = () => {};
  private logger_: ReadAnythingLogger = ReadAnythingLogger.getInstance();
  private contentBrowserProxy_: ContentBrowserProxy =
      ContentBrowserProxyImpl.getInstance();
  private visualBrowserProxy_: VisualBrowserProxy =
      VisualBrowserProxyImpl.getInstance();

  // Used to check if focus is currently on the PreviewPlayButton of the
  // VOICE_SELECTION submenu.
  private isOnPreviewPlayButton = false;

  override connectedCallback() {
    super.connectedCallback();
    this.pointerEventCallback_ = this.onPointerEvent_.bind(this);
    this.keyDownCallback_ = this.onKeyDown_.bind(this);
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.close();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('linksEnabled') ||
        changedProperties.has('imagesEnabled') ||
        changedProperties.has('isImmersiveMode') ||
        changedProperties.has('isReadAnythingPinned') ||
        changedProperties.has('isSpeechActive') ||
        changedProperties.has('showLineFocusNewBadge')) {
      this.initializeMenuOptions_();
    }
  }

  protected getAriaExpanded_(item: SettingsItem): string|typeof nothing {
    if (item.itemType !== SettingsItemType.MENU) {
      return nothing;
    }
    return this.currentOpenId_ === item.id ? 'true' : 'false';
  }

  // TODO(crbug.com/532659261): Remove initializeMenuOptionsLegacy_() once
  // the Improved Read Aloud feature flag is defaulted to true and cleaned up.
  private initializeMenuOptionsLegacy_(): SettingsOption[] {
    const optionIDs: SettingsOption[] = [
      SettingsOption.COLOR,
      SettingsOption.FONT,
      SettingsOption.LINE_SPACING,
      SettingsOption.LETTER_SPACING,
      SettingsOption.VOICE_SELECTION,
      SettingsOption.VOICE_HIGHLIGHT,
      SettingsOption.LINE_FOCUS,
    ];

    optionIDs.push(SettingsOption.PRESENTATION);
    if (this.visualBrowserProxy_.isReadAnythingTranslateEntryPointEnabled()) {
      optionIDs.push(SettingsOption.TRANSLATION_REQUESTED);
    }
    optionIDs.push(SettingsOption.LINKS);
    optionIDs.push(SettingsOption.IMAGES);

    if (this.isImmersiveMode) {
      optionIDs.push(SettingsOption.PINNED_TO_TOOLBAR);
    }

    if (this.contentBrowserProxy_.isReadAnythingSendFeedbackEnabled() &&
        loadTimeData.getBoolean('canShowFeedback')) {
      optionIDs.push(SettingsOption.SEND_FEEDBACK);
    }

    return optionIDs;
  }

  private initializeMenuOptionsForImprovedUi_(): SettingsOption[] {
    const optionIDs: SettingsOption[] = [
      SettingsOption.APPEARANCE,
      SettingsOption.MEDIA,
      SettingsOption.TEXT,
      SettingsOption.AUDIO,
      SettingsOption.LINE_FOCUS,
    ];

    if (this.visualBrowserProxy_.isReadAnythingTranslateEntryPointEnabled()) {
      optionIDs.push(SettingsOption.TRANSLATION_REQUESTED);
    }

    if (this.isImmersiveMode) {
      optionIDs.push(SettingsOption.PINNED_TO_TOOLBAR);
    }

    if (this.contentBrowserProxy_.isReadAnythingSendFeedbackEnabled() &&
        loadTimeData.getBoolean('canShowFeedback')) {
      optionIDs.push(SettingsOption.SEND_FEEDBACK);
    }

    return optionIDs;
  }

  private initializeMenuOptions_() {
    let optionIDs: SettingsOption[];
    if (this.visualBrowserProxy_.isReadAnythingImprovedUiEnabled()) {
      optionIDs = this.initializeMenuOptionsForImprovedUi_();
    } else {
      optionIDs = this.initializeMenuOptionsLegacy_();
    }

    this.options_ = optionIDs.map(id => {
      const original = MENU_ITEM_DATA[id];
      let title = loadTimeData.getString(original.title);
      let ariaLabel = title;
      let checked = false;
      let disabled = false;
      let icon = original.icon;

      if (id === SettingsOption.LINE_FOCUS &&
          this.visualBrowserProxy_.isReadAnythingImprovedUiEnabled()) {
        icon = 'read-anything:service_toolbox';
        title = loadTimeData.getString('toolsLabel');
        ariaLabel = title;
      }

      if (id === SettingsOption.IMAGES) {
        checked = this.imagesEnabled;
        disabled = this.isSpeechActive;
        ariaLabel = this.getImageItemLabels();
      }

      if (id === SettingsOption.LINKS) {
        checked = this.linksEnabled;
        ariaLabel = this.getLinkItemLabels();
        // Since links are disabled when read aloud is playing, the links
        // toggle should also be disabled.
        disabled = this.isSpeechActive;
      }

      const showBadge =
          (id === SettingsOption.LINE_FOCUS) && this.showLineFocusNewBadge;
      if (id === SettingsOption.PINNED_TO_TOOLBAR) {
        checked = this.isReadAnythingPinned;
        ariaLabel = this.getPinItemLabels();
      }

      return {
        ...original,
        id,
        title,
        icon,
        ariaLabel,
        checked,
        disabled,
        showBadge,
      };
    });

    // There should be a separator between the menu items and the action/toggle
    // items. The base combination is on the Translate action or Links toggle.
    this.options_.forEach(option => {
      if (option.itemType === SettingsItemType.TOGGLE ||
          option.itemType === SettingsItemType.ACTION) {
        option.showSeparator = false;
      }
    });

    // Add the separator to the first action or toggle item.
    const firstActionOrToggle = this.options_.find(item => {
      return item.itemType === SettingsItemType.TOGGLE ||
          item.itemType === SettingsItemType.ACTION;
    });
    if (firstActionOrToggle) {
      firstActionOrToggle.showSeparator = true;
    }
  }

  private getLinkItemLabels() {
    if (this.linksEnabled) {
      return loadTimeData.getString('disableLinksLabel');
    }

    return loadTimeData.getString('enableLinksLabel');
  }

  private getImageItemLabels() {
    if (this.imagesEnabled) {
      return loadTimeData.getString('disableImagesLabel');
    }

    return loadTimeData.getString('enableImagesLabel');
  }

  private getPinItemLabels() {
    if (this.isReadAnythingPinned) {
      return loadTimeData.getString('enablePinLabel');
    }

    return loadTimeData.getString('disablePinLabel');
  }

  protected onMenuItemClick_(e: Event) {
    e.stopImmediatePropagation();
    const currentTarget = e.currentTarget as HTMLElement;
    const index = Number.parseInt(currentTarget.dataset['index']!);
    const item = this.options_[index];
    if (!item || item.disabled) {
      return;
    }

    if (item.itemType === SettingsItemType.ACTION) {
      this.onActionMenuItemClick_(item);
      return;
    }

    if (item.itemType === SettingsItemType.TOGGLE) {
      this.onToggleMenuItemClick_(item);
      return;
    }

    this.clearTimers_();

    const newMenuId = item.id;
    if (this.currentOpenId_ === newMenuId) {
      return;
    }

    const previousId = this.currentOpenId_;
    this.currentOpenId_ = newMenuId;
    this.lastMenuOpenTime_ = Date.now();
    this.fire(ToolbarEvent.OPEN_SETTINGS_SUBMENU, {
      id: newMenuId,
      previousId,
      target: currentTarget,
    });
  }

  private onActionMenuItemClick_(item: SettingsItem) {
    if (item.itemType !== SettingsItemType.ACTION || item.disabled) {
      return;
    }

    // Close any open submenus before firing the action event.
    if (this.currentOpenId_) {
      this.fire(ToolbarEvent.CLOSE_SUBMENU_REQUESTED, {
        previousId: this.currentOpenId_,
      });
      this.currentOpenId_ = null;
    }

    if (item.id === SettingsOption.TRANSLATION_REQUESTED) {
      this.logger_.logSettingsAction(
          ReadAnythingSettingsAction.TRANSLATE_ACTION);
      this.fire(ToolbarEvent.TRANSLATION_REQUESTED);
    } else if (item.id === SettingsOption.SEND_FEEDBACK) {
      this.logger_.logSettingsAction(
          ReadAnythingSettingsAction.SEND_FEEDBACK_ACTION);
      this.fire(ToolbarEvent.SEND_FEEDBACK);
    }
    this.close();
  }

  private onToggleMenuItemClick_(item: SettingsItem) {
    if (item.itemType !== SettingsItemType.TOGGLE || item.disabled) {
      return;
    }

    if (item.id === SettingsOption.LINKS) {
      this.fire(ToolbarEvent.LINKS);
    } else if (item.id === SettingsOption.IMAGES) {
      this.fire(ToolbarEvent.IMAGES);
    } else if (item.id === SettingsOption.PINNED_TO_TOOLBAR) {
      this.fire(ToolbarEvent.PIN);
    }
  }

  protected onPointerenter_(e: PointerEvent) {
    if (this.$.lazyMenu.get().classList.contains(KEYBOARD_NAV_CLASS)) {
      if (!this.lastPointerPosition_) {
        this.lastPointerPosition_ = {x: e.screenX, y: e.screenY};
      }
      return;
    }
    this.lastPointerPosition_ = {x: e.screenX, y: e.screenY};
    this.handlePointerEnter_(e.currentTarget as HTMLElement);
  }

  private handlePointerEnter_(currentTarget: HTMLElement|null) {
    this.clearTimers_();

    if (!currentTarget) {
      return;
    }

    const activeItems =
        this.shadowRoot?.querySelectorAll<HTMLElement>('.active');
    for (const activeItem of activeItems) {
      activeItem.classList.remove('active');
    }

    const index = Number.parseInt(currentTarget.dataset['index']!);
    const item = this.options_[index];
    if (!item || item.itemType === SettingsItemType.TOGGLE ||
        item.itemType === SettingsItemType.ACTION) {
      // If there is an open submenu, close it.
      if (this.currentOpenId_) {
        this.fire(ToolbarEvent.CLOSE_SUBMENU_REQUESTED, {
          previousId: this.currentOpenId_,
        });
        this.currentOpenId_ = null;
      }
      return;
    }

    const newMenuId = item.id;
    if (this.currentOpenId_ === newMenuId) {
      return;
    }

    // If the menu was just opened, add a delay to prevent accidental switching.
    const timeSinceLastOpen = Date.now() - this.lastMenuOpenTime_;
    const delay = timeSinceLastOpen < SUBMENU_SHOW_DELAY_MS ?
        SUBMENU_SHOW_DELAY_MS :
        MENU_SHOW_DELAY_MS;

    this.openTimer_ = window.setTimeout(() => {
      const previousId = this.currentOpenId_;
      this.currentOpenId_ = newMenuId;
      this.lastMenuOpenTime_ = Date.now();
      this.fire(ToolbarEvent.OPEN_SETTINGS_SUBMENU, {
        id: newMenuId,
        previousId,
        target: currentTarget,
      });
    }, delay);
  }

  protected onPointerleave_(event: PointerEvent) {
    if (this.$.lazyMenu.get().classList.contains(KEYBOARD_NAV_CLASS)) {
      return;
    }

    // Clear the open timer so that submenus aren't opened after the cursor
    // stops hovering.
    this.clearOpenTimer_();

    // TODO (crbug.com/473578189): Make submenus children of the settings menu
    // The submenus are siblings of this menu, living inside the same host
    // (the toolbar). We use the host as a boundary to avoid traversing the
    // entire document if the cursor leaves the toolbar completely.
    const boundary = (this.getRootNode() as ShadowRoot)?.host;
    let current = event.relatedTarget as Element | null;
    let isOverSubmenu = false;

    // Manually walk up the DOM to check if the cursor moved into a submenu.
    // We cannot use element.closest() because it does not pierce Shadow DOM
    // boundaries, and event.composedPath() only applies to the event target
    // (the element we are leaving), not the relatedTarget (the destination).
    while (current && current !== boundary) {
      if (current.classList && current.classList.contains('settings-submenu')) {
        isOverSubmenu = true;
        break;
      }
      // Move up the tree, piercing through shadow roots if necessary.
      current =
          current.parentElement || (current.getRootNode() as ShadowRoot)?.host;
    }

    if (!isOverSubmenu) {
      this.startCloseTimer_();
    }
  }

  private startCloseTimer_() {
    if (this.closeTimer_) {
      return;
    }

    this.closeTimer_ = window.setTimeout(() => {
      this.fire(
          ToolbarEvent.OPEN_SETTINGS_SUBMENU,
          {id: null, previousId: this.currentOpenId_, target: null});
      this.closeTimer_ = null;
      this.currentOpenId_ = null;
    }, MENU_SHOW_DELAY_MS);
  }

  private clearTimers_() {
    this.clearOpenTimer_();
    this.clearCloseTimer_();
  }

  private clearOpenTimer_() {
    if (this.openTimer_) {
      clearTimeout(this.openTimer_);
      this.openTimer_ = null;
    }
  }

  private clearCloseTimer_() {
    if (this.closeTimer_) {
      clearTimeout(this.closeTimer_);
      this.closeTimer_ = null;
    }
  }

  open(anchor: HTMLElement) {
    const menu = this.$.lazyMenu.get();
    // Start in keyboard-nav mode so a stationary cursor resting where the menu
    // opens does not trigger hover behavior. This does not impact mouse users
    // because moving the mouse exits keyboard-nav mode, and clicking menu
    // items works regardless.
    menu.classList.add(KEYBOARD_NAV_CLASS);
    this.lastPointerPosition_ = null;
    openMenu(menu, anchor);
    window.addEventListener('keydown', this.keyDownCallback_, {capture: true});
    this.interceptedEvents_.forEach(eventType => {
      window.addEventListener(
          eventType, this.pointerEventCallback_, {capture: true});
    });
    this.fire(ToolbarEvent.SETTINGS_OPENED);
  }

  protected onClose_() {
    this.close();
  }

  close() {
    this.clearTimers_();
    this.$.lazyMenu.get().close();
    window.removeEventListener(
        'keydown', this.keyDownCallback_, {capture: true});
    this.interceptedEvents_.forEach(eventType => {
      window.removeEventListener(
          eventType, this.pointerEventCallback_, {capture: true});
    });
    this.currentOpenId_ = null;
    this.lastPointerPosition_ = null;
    this.fire(ToolbarEvent.SETTINGS_CLOSED);
  }

  private handlePointerMove_(e: PointerEvent) {
    // Use screen coordinates so layout or animation shifts (such as the side
    // panel sliding in) under a stationary cursor are not treated as pointer
    // movement. Also ignore the first pointermove after opening so a
    // browser-synthesized move over a stationary cursor does not exit
    // keyboard-nav mode.
    const currentPosition = {x: e.screenX, y: e.screenY};
    if (!this.lastPointerPosition_) {
      this.lastPointerPosition_ = currentPosition;
      return;
    }
    const hasPointerMoved = currentPosition.x !== this.lastPointerPosition_.x ||
        currentPosition.y !== this.lastPointerPosition_.y;
    this.lastPointerPosition_ = currentPosition;
    if (!hasPointerMoved) {
      return;
    }

    this.isOnPreviewPlayButton = false;
    const menu = this.$.lazyMenu.get();
    if (!menu.classList.contains(KEYBOARD_NAV_CLASS)) {
      return;
    }

    menu.classList.remove(KEYBOARD_NAV_CLASS);
    const hoveredRow = e.composedPath().find(
        (el): el is HTMLElement =>
            el instanceof HTMLElement && el.classList.contains('menu-row'));
    if (hoveredRow) {
      this.handlePointerEnter_(hoveredRow);
    }
  }

  // Immersive design uses non-modal menus to support submenus. Since non-modal
  // menus don't automatically block background interactions, this handler
  // manually intercepts events to:
  // 1. Prevent interactions with elements outside the menu.
  // 2. Close the menu when clicking outside (simulating modal behavior).
  private onPointerEvent_(e: Event) {
    if (e.type === 'pointermove' && e instanceof PointerEvent) {
      this.handlePointerMove_(e);
    } else {
      // Whenever the user clicks the mouse, reset state for
      // isOnPreviewPlayButton.
      this.isOnPreviewPlayButton = false;
    }

    let isInsideSubmenu = false;
    let isInsideMain = false;
    const path = e.composedPath();
    for (const el of path) {
      if (!(el instanceof HTMLElement)) {
        continue;
      }

      isInsideSubmenu = el.classList.contains('settings-submenu');
      isInsideMain = el.id === 'settingsMenu';

      if (isInsideSubmenu || isInsideMain) {
        break;
      }
    }

    // When the user moves out of an item, we start a close timer that
    // closes any opened submenu. If the user moves from an item into a submenu
    // we should cancel the close timer, as the user intentionally moved into
    // the submenu.
    if (e.type === 'pointermove' && isInsideSubmenu &&
        !this.$.lazyMenu.get().classList.contains(KEYBOARD_NAV_CLASS)) {
      if (this.currentOpenId_) {
        const activeItem = this.shadowRoot?.querySelector<HTMLElement>(
            `#${this.currentOpenId_}`);
        if (activeItem) {
          activeItem.classList.add('active');
        }
      }
      this.clearCloseTimer_();
    }

    if (isInsideSubmenu || isInsideMain) {
      return;
    }

    e.preventDefault();
    e.stopPropagation();
    e.stopImmediatePropagation();


    // We return early to wait for the full 'click' event before closing the
    // menu.
    if (e.type === 'pointerdown') {
      return;
    }

    if (e.type === 'click') {
      this.fire(
          ToolbarEvent.CLOSE_ALL_MENUS, {previousId: this.currentOpenId_});
    }
  }

  private onKeyDown_(e: KeyboardEvent) {
    if (e.composedPath().some(
            el => el instanceof HTMLElement && el.tagName === 'CR-DIALOG')) {
      return;
    }

    const key = e.key;
    if (isVerticalArrow(key) || isForwardArrow(key) || isBackwardArrow(key) ||
        isActivationKey(key) || key === 'Escape') {
      this.clearTimers_();

      const menu = this.$.lazyMenu.get();
      if (!menu.classList.contains(KEYBOARD_NAV_CLASS)) {
        menu.classList.add(KEYBOARD_NAV_CLASS);
      }
    }

    // Handle Escape or horizontal backward navigation to close the currently
    // open submenu. We consume the event to stop further propagation.
    if (this.currentOpenId_ &&
        (key === 'Escape' || (isBackwardArrow(key) && !isVerticalArrow(key)))) {
      // if backward horizontal arrow is pressed and focus is on the preview
      // play button, let the VOICE_SELECTION submenu handle backwards arrow.
      if (key !== 'Escape' && this.isOnPreviewPlayButton) {
        this.isOnPreviewPlayButton = false;
        return;
      }
      e.stopPropagation();
      e.preventDefault();
      this.fire(
          ToolbarEvent.CLOSE_SUBMENU_REQUESTED,
          {previousId: this.currentOpenId_});
      this.currentOpenId_ = null;
      return;
    }

    if (isForwardArrow(key) && !isVerticalArrow(key)) {
      const focused = this.shadowRoot.activeElement as HTMLElement;
      // If focus is null, do nothing.
      if (!focused) {
        return;
      }
      // If forward-horizontal arrow is pressed and we are on VOICE_SELECTION
      // submenu, set isOnPreviewPlayButton to true to indicate current focus.
      if (this.currentOpenId_ &&
          this.currentOpenId_ === SettingsOption.VOICE_SELECTION &&
          !focused?.classList.contains('menu-row')) {
        this.isOnPreviewPlayButton = true;
        return;
      }
      e.stopPropagation();
      e.preventDefault();

      const index = Number.parseInt(focused.dataset['index']!);
      const item = this.options_[index];
      if (!item || item.itemType === SettingsItemType.TOGGLE ||
          item.itemType === SettingsItemType.ACTION) {
        return;
      }

      focused.click();
    }
  }


}

declare global {
  interface HTMLElementTagNameMap {
    'settings-menu': SettingsMenuElement;
  }
}

customElements.define(SettingsMenuElement.is, SettingsMenuElement);
