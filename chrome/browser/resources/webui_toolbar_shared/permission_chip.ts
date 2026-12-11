// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_icon/cr_icon.js';
import './icons.js';

import {assertNotReachedCase} from '//resources/js/assert.js';
import {TrackedElementManager} from '//resources/js/tracked_element/tracked_element_manager.js';
import {ensureTransitionEndEvent} from '//resources/js/util.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {HelpBubbleMixinLit} from 'chrome://resources/cr_components/help_bubble/help_bubble_mixin_lit.js';

import {AnimationTracker} from './animation_tracker.js';
import {HelpBubbleRegistrationTracker} from './help_bubble_registration_tracker.js';
import {getCss} from './permission_chip.css.js';
import {getHtml} from './permission_chip.html.js';
import type {PermissionChipDelegate} from './permission_chip_delegate.js';
import {isPrimaryClick} from './toolbar_button.js';
import {LhsChipIdentifier, PermissionAction, PermissionChipTheme, PermissionPromptStyle} from './toolbar_ui_api_data_model.mojom-webui.js';
import type {PermissionChipState} from './toolbar_ui_api_data_model.mojom-webui.js';

const PermissionChipElementBase = HelpBubbleMixinLit(CrLitElement);

export interface PermissionChipElement {
  $: {
    chip: HTMLButtonElement,
    message: HTMLSpanElement,
  };
}

export class PermissionChipElement extends PermissionChipElementBase {
  static get is() {
    return 'permission-chip';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      delegate: {type: Object},
      chipState: {type: Object},
      hasDivider: {type: Boolean, attribute: 'has-divider', reflect: true},
      isFullyCollapsed_: {type: Boolean},
      permissionBubblesKeyboardNavigable: {type: Boolean},
    };
  }

  accessor delegate: PermissionChipDelegate|null = null;
  accessor chipState: PermissionChipState|null = null;
  accessor hasDivider: boolean = false;
  accessor permissionBubblesKeyboardNavigable: boolean = false;
  protected accessor isFullyCollapsed_: boolean = true;

  private registrationTracker_ = new HelpBubbleRegistrationTracker(this, {
    getOptions: () => {
      return {
        onHighlightChanged: (highlighted: boolean) => {
          this.setAnchorHighlighted_(highlighted);
        },
      };
    },
    onReset:
        () => {
          this.setAnchorHighlighted_(false);
        },
  });

  override connectedCallback() {
    super.connectedCallback();
    // Re-sync tracking when re-attached after a disconnect or connected after
    // rendering while detached (no-op on initial connect if updated() already
    // registered).
    this.updateTracking_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.registrationTracker_.onDisconnected();
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (changedProperties.has('chipState')) {
      this.updateColors_();
      this.onChipStateChanged_();
      this.updateTracking_();
    }
    if (changedProperties.has('permissionBubblesKeyboardNavigable')) {
      this.updateTabIndex_();
    }
  }

  private onChipStateChanged_() {
    if (!this.chipState || !this.chipState.isVisible) {
      this.isFullyCollapsed_ = true;
      return;
    }

    if (this.chipState.isFullyCollapsed === this.isFullyCollapsed_) {
      return;
    }

    this.isFullyCollapsed_ = this.chipState.isFullyCollapsed;
    const isCollapsed = this.isFullyCollapsed_;

    // In Native Views, animation state transitions are perfectly
    // synchronized. In WebUI, the state change updates the DOM, which
    // triggers a CSS transition. We must wait for this transition to
    // complete before telling C++ the animation is over. If we fire this
    // Mojo IPC synchronously, C++ will instantly hide the element and
    // kill the animation prematurely.
    const fireIpc = () => {
      if (isCollapsed) {
        this.delegate?.onChipCollapseAnimationEnded(this.getIdentifier_());
      } else {
        this.delegate?.onChipExpandAnimationEnded(this.getIdentifier_());
      }
    };

    // When animations are disabled (e.g. prefers-reduced-motion), Native Views
    // (AnimatingLayoutManager) transitions state synchronously. We purposely
    // fire the IPC immediately here (without waiting for DOM updates or CSS
    // transitions) to enforce correct timeline parity with the backend and
    // prevent race conditions.
    if (!AnimationTracker.showAnimations) {
      fireIpc();
      return;
    }

    const messageEl = this.$.message;
    messageEl.addEventListener('transitionend', fireIpc, {once: true});
    // Fallback in case there is no CSS transition (e.g., hidden
    // element) or the tab is backgrounded, which might delay or
    // suppress transitionend. `ensureTransitionEndEvent` fetches the
    // duration from the CSS.
    ensureTransitionEndEvent(messageEl);
  }

  // Dynamically start/stop tracking based on visibility. Since the chips are
  // permanently in the DOM to support exit animations, unconditionally tracking
  // them in connectedCallback would register them immediately upon initial
  // connection. This occurs before the WebUI receives its initial sync state
  // from C++, sending Mojo messages prematurely and breaking unit tests (like
  // Sync Enabled) that assert 0 tracked elements before sync.
  private updateTracking_() {
    if (!this.chipState?.isVisible) {
      this.registrationTracker_.sync(null);
      return;
    }
    this.registrationTracker_.sync(
        this.id === 'request-chip' ?
            'PermissionChipView::kPermissionRequestChipElementId' :
            'PermissionChipView::kIndicatorChipElementId');
  }

  private setAnchorHighlighted_(highlighted: boolean) {
    if (this.hasAttribute('anchor-highlighted') === highlighted) {
      return;
    }
    // Manually toggle the DOM attribute to bypass Lit's asynchronous update
    // batching, ensuring the style updates synchronously.
    // TODO(crbug.com/502598627): Re-evaluate how big the visual flash problem
    // is, and whether we really need to manually toggle it or if we can use a
    // reflected Lit property.
    this.toggleAttribute('anchor-highlighted', highlighted);
    if (this.hasUpdated) {
      this.updateTabIndex_();
    }
  }

  private getIdentifier_(): LhsChipIdentifier {
    return this.id === 'request-chip' ? LhsChipIdentifier.kPermissionRequest :
                                        LhsChipIdentifier.kPermissionIndicator;
  }

  protected onPointerenter_() {
    this.delegate?.onChipPointerEntered(this.getIdentifier_());
  }

  protected onPointerleave_() {
    this.delegate?.onChipPointerExited(this.getIdentifier_());
  }

  protected onPointercancel_() {
    this.onPointerleave_();
  }

  override focus(options?: FocusOptions) {
    this.$.chip.focus(options);
  }

  protected onFocus_() {
    this.delegate?.onChipFocusChanged?.(this.getIdentifier_(), true);
  }

  protected onBlur_() {
    this.delegate?.onChipFocusChanged?.(this.getIdentifier_(), false);
  }

  protected onPointerdown_(e: PointerEvent) {
    if (!isPrimaryClick(e)) {
      return;
    }
    this.delegate?.onChipMousePressed(this.getIdentifier_());
  }

  protected onClick_(e: PointerEvent) {
    if (!this.chipState) {
      return;
    }
    TrackedElementManager.getInstance().notifyElementActivated(this);
    // Note:'click' event dispatches using PointerEvents. Keyboard clicks
    // (Enter/Space) also dispatch PointerEvents, but they have an empty
    // pointerType (""). We only want to suppress true pointer interactions
    // (mouse, touch, pen).
    this.delegate?.onChipClicked(
        this.getIdentifier_(), e.pointerType !== '', this.chipState.stateToken);
  }

  // Computes the foreground and background colors for the chip based on its
  // logical state (theme, user decision, prompt style).
  // Replicating this logic in TypeScript instead of passing explicit colors
  // over Mojo is the standard WebUI approach. It preserves the separation of
  // concerns: C++ dictates the logical state, and WebUI CSS handles the actual
  // color resolution (automatically managing light/dark mode variations).
  // This logic must strictly mirror the Native Views implementation found in:
  // - PermissionChipView::GetForegroundColor()
  // - PermissionChipView::GetBackgroundColor()
  private updateColors_() {
    if (!this.chipState) {
      return;
    }

    let bgColor = 'var(--color-omnibox-chip-background)';
    let fgColor = 'var(--color-omnibox-chip-foreground-normal-visibility)';

    switch (this.chipState.theme) {
      case PermissionChipTheme.kActivityIndicator:
      case PermissionChipTheme.kInUseActivityIndicator:
        bgColor =
            'var(--color-omnibox-chip-in-use-activity-indicator-background)';
        fgColor =
            'var(--color-omnibox-chip-in-use-activity-indicator-foreground)';
        break;
      case PermissionChipTheme.kBlockedActivityIndicator:
        bgColor =
            'var(--color-omnibox-chip-blocked-activity-indicator-background)';
        fgColor =
            'var(--color-omnibox-chip-blocked-activity-indicator-foreground)';
        break;
      case PermissionChipTheme.kOnSystemBlockedActivityIndicator:
        bgColor = 'var(--color-omnibox-chip-' +
            'on-system-blocked-activity-indicator-background)';
        fgColor = 'var(--color-omnibox-chip-' +
            'on-system-blocked-activity-indicator-foreground)';
        break;
      case PermissionChipTheme.kLowVisibility:
        fgColor = 'var(--color-omnibox-chip-foreground-low-visibility)';
        break;
      case PermissionChipTheme.kNormalVisibility:
      case PermissionChipTheme.kUnspecified:
        break;
      default:
        assertNotReachedCase(this.chipState.theme);
    }

    // Apply native fallback color logic for foreground text and icon.
    // This logic only applies if the theme isn't one of the special indicators.
    // (In native, GetForegroundColor() returns early for the indicators above).
    if (this.chipState.theme === PermissionChipTheme.kNormalVisibility ||
        this.chipState.theme === PermissionChipTheme.kLowVisibility) {
      if (this.chipState.promptStyle === PermissionPromptStyle.kQuietChip) {
        fgColor = 'var(--color-omnibox-chip-foreground-low-visibility)';
      }

      switch (this.chipState.userDecision) {
        case PermissionAction.kGranted:
        case PermissionAction.kGrantedOnce:
          fgColor = 'var(--color-omnibox-chip-foreground-normal-visibility)';
          break;
        case PermissionAction.kDenied:
        case PermissionAction.kDismissed:
        case PermissionAction.kIgnored:
        case PermissionAction.kRevoked:
          fgColor = 'var(--color-omnibox-chip-foreground-low-visibility)';
          break;
        case PermissionAction.kUnspecified:
          break;
        default:
          assertNotReachedCase(this.chipState.userDecision);
      }

      if (this.chipState.shouldShowBlockedIcon) {
        fgColor = 'var(--color-omnibox-chip-foreground-low-visibility)';
      }
    }

    this.style.setProperty('--chip-bg-color', bgColor);
    this.style.setProperty('--chip-fg-color', fgColor);
  }

  // The browser resolves the chip's vector icon to an id in the
  // `webui-toolbar-shared` iconset (see `WebUIPermissionChip::SetChipIcon()`),
  // or sends an empty string when the chip has no icon.
  protected getIconName_(): string {
    return this.chipState?.iconName || '';
  }

  private updateTabIndex_() {
    this.$.chip.tabIndex = this.effectiveTabIndex_();
  }

  private effectiveTabIndex_(): number {
    // If bubbles aren't tab accessible, make sure at least chips are.
    if (!this.permissionBubblesKeyboardNavigable) {
      return 0;
    }

    // If we have a bubble, don't be tab focusable, since we want focus to
    // go directly there.
    return this.hasAttribute('anchor-highlighted') ? -1 : 0;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'permission-chip': PermissionChipElement;
  }
}

customElements.define(PermissionChipElement.is, PermissionChipElement);
