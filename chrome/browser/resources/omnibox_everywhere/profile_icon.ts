// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/icons.html.js';

import {SearchboxBrowserProxy} from '//resources/cr_components/searchbox/searchbox_browser_proxy.js';
import {AnchorAlignment} from '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrActionMenuElement} from '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import {I18nMixinLit} from '//resources/cr_elements/i18n_mixin_lit.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PageCallbackRouter} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {Url} from '//resources/mojo/url/mojom/url.mojom-webui.js';

import {browserProxyFactory as omniboxEverywhereProxyFactory} from './omnibox_everywhere.mojom-webui.js';
import type {OtherEligibleProfileInfo, PageCallbackRouter as OmniboxEverywherePageCallbackRouter, PageHandlerInterface as OmniboxEverywherePageHandlerInterface} from './omnibox_everywhere.mojom-webui.js';
import {getCss} from './profile_icon.css.js';
import {getHtml} from './profile_icon.html.js';

export interface OmniboxEverywhereProfileIconElement {
  $: {
    profileContainer: HTMLButtonElement,
    profileMenu: CrActionMenuElement,
  };
}

const OmniboxEverywhereProfileIconElementBase = I18nMixinLit(CrLitElement);

export class OmniboxEverywhereProfileIconElement extends
    OmniboxEverywhereProfileIconElementBase {
  static get is() {
    return 'omnibox-everywhere-profile-icon';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      hasVirtualFocus: {type: Boolean, reflect: true},
      removeFromTabOrder: {type: Boolean},
      isEnterpriseProfile_: {
        type: Boolean,
        reflect: true,
        attribute: 'is-enterprise-profile',
      },
      profileAvatarUrl_: {type: String},
      profileName_: {type: String},
      profileEmail_: {type: String},
      otherProfiles_: {type: Array},
    };
  }

  // Set by `<omnibox-everywhere-omnibox>` while the profile button has virtual
  // focus, which keeps DOM focus on the input.
  accessor hasVirtualFocus: boolean = false;
  // Set by `<omnibox-everywhere-omnibox>` while virtual focus handles Tab, as
  // for the other input row buttons.
  accessor removeFromTabOrder: boolean = false;
  protected accessor isEnterpriseProfile_: boolean =
      loadTimeData.getBoolean('isEnterpriseProfile');
  protected accessor profileAvatarUrl_: string =
      loadTimeData.getString('profileAvatarUrl');
  protected accessor profileName_: string =
      loadTimeData.getString('profileName');
  protected accessor profileEmail_: string =
      loadTimeData.getString('profileEmail');
  protected accessor otherProfiles_: OtherEligibleProfileInfo[] = [];
  protected readonly profilePickerEnabled_: boolean =
      loadTimeData.getBoolean('omniboxEverywhereProfilePickerEnabled');

  private callbackRouter_: PageCallbackRouter =
      SearchboxBrowserProxy.getInstance().callbackRouter;
  private omniboxEverywhereHandler_: OmniboxEverywherePageHandlerInterface =
      omniboxEverywhereProxyFactory.getInstance().handler;
  private omniboxEverywhereCallbackRouter_:
      OmniboxEverywherePageCallbackRouter =
          omniboxEverywhereProxyFactory.getInstance().callbackRouter;
  private updateProfileInfoListenerId_: number|null = null;
  private updateOtherEligibleProfilesForSwitchListenerId_: number|null = null;
  private isOpeningMenu_: boolean = false;
  private hasPushedOtherProfiles_: boolean = false;

  get isMenuOpen(): boolean {
    return this.isOpeningMenu_ || this.$.profileMenu.open;
  }

  /** Whether the profile button opens the profile menu. */
  get isMenuEnabled(): boolean {
    return this.profilePickerEnabled_;
  }

  // Closes the unbounded menu when Loomnibox hides in place (keeping the DOM
  // connected without firing disconnectedCallback).
  private onVisibilityChange_ = () => {
    if (document.hidden && this.isMenuOpen) {
      this.$.profileMenu.close();
    }
  };

  override connectedCallback() {
    super.connectedCallback();
    this.updateProfileInfoListenerId_ =
        this.callbackRouter_.updateProfileInfo.addListener(
            (avatarUrl: Url, name: string, email: string) => {
              loadTimeData.overrideValues({
                profileAvatarUrl: avatarUrl,
                profileName: name,
                profileEmail: email,
              });
              this.profileAvatarUrl_ = avatarUrl;
              this.profileName_ = name;
              this.profileEmail_ = email;
            });
    if (this.profilePickerEnabled_) {
      this.hasPushedOtherProfiles_ = false;
      this.updateOtherEligibleProfilesForSwitchListenerId_ =
          this.omniboxEverywhereCallbackRouter_
              .updateOtherEligibleProfilesForSwitch.addListener(
                  (profiles: OtherEligibleProfileInfo[]) => {
                    this.hasPushedOtherProfiles_ = true;
                    this.otherProfiles_ = profiles;
                  });
      this.omniboxEverywhereHandler_.getOtherEligibleProfilesForSwitch()
          ?.then(({profiles}) => {
            if (this.isConnected && !this.hasPushedOtherProfiles_) {
              this.otherProfiles_ = profiles;
            }
          })
          .catch(() => {});
    }
    document.addEventListener('visibilitychange', this.onVisibilityChange_);
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    // Closes the unbounded menu when <omnibox-everywhere-omnibox> unmounts
    // while the document remains visible (e.g. switching to Composebox).
    if (this.isMenuOpen) {
      this.$.profileMenu.close(/*unboundedAlreadyDismissed=*/ true);
    }
    if (this.updateProfileInfoListenerId_ !== null) {
      this.callbackRouter_.removeListener(this.updateProfileInfoListenerId_);
      this.updateProfileInfoListenerId_ = null;
    }
    if (this.updateOtherEligibleProfilesForSwitchListenerId_ !== null) {
      this.omniboxEverywhereCallbackRouter_.removeListener(
          this.updateOtherEligibleProfilesForSwitchListenerId_);
      this.updateOtherEligibleProfilesForSwitchListenerId_ = null;
    }
    document.removeEventListener('visibilitychange', this.onVisibilityChange_);
  }

  protected getProfileTooltip_(): string {
    return [
      this.i18n('profileTooltipHeader'),
      this.profileName_,
      this.profileEmail_,
    ].filter(Boolean)
        .join('\n');
  }

  /** Returns the label screen readers narrate for the profile button. */
  getA11yLabel(): string {
    return [
      this.i18n('profileTooltipHeader'),
      this.profileName_,
      this.profileEmail_,
    ].filter(Boolean)
        .join(' ');
  }

  /**
   * Opens the profile menu, or closes it if it is open. Does nothing when the
   * profile picker is off. Runs on click, and from the omnibox while the
   * button has virtual focus.
   */
  async toggleMenu(): Promise<void> {
    if (!this.isMenuEnabled) {
      return;
    }
    if (this.isMenuOpen) {
      this.$.profileMenu.close();
      return;
    }
    // The redesigned profile card (320-360px) is larger than the collapsed
    // popup; fall back to the native picker if unbounded mode is unavailable
    // so the menu does not render clipped.
    const isUnbounded = await this.$.profileMenu.setUnbounded();
    if (!this.isConnected || this.isMenuOpen) {
      return;
    }
    if (!isUnbounded) {
      SearchboxBrowserProxy.getInstance().handler.openProfilePicker();
      return;
    }
    this.isOpeningMenu_ = true;
    try {
      this.$.profileMenu.showAt(this.$.profileContainer, {
        anchorAlignmentX: AnchorAlignment.BEFORE_END,
        anchorAlignmentY: AnchorAlignment.AFTER_END,
        noOffset: true,
      });
    } finally {
      this.isOpeningMenu_ = false;
    }
  }

  protected onProfileIconClick_(): Promise<void> {
    return this.toggleMenu();
  }

  protected onOtherProfileClick_(e: Event) {
    const index = Number((e.currentTarget as HTMLElement).dataset['index']);
    const profile = this.otherProfiles_[index];
    if (profile) {
      this.omniboxEverywhereHandler_.switchToProfile(profile.id);
    }
    this.$.profileMenu.close();
  }

  // `<cr-action-menu>` focuses items with `{preventScroll: true}` in unbounded
  // mode, so keep `.other-profiles-list` scrolled to the focused item.
  protected onOtherProfilesFocusin_(e: FocusEvent) {
    const list = e.currentTarget as HTMLElement;
    const item =
        (e.target as HTMLElement | null)?.closest('.other-profile-item');
    if (!item) {
      return;
    }
    const listRect = list.getBoundingClientRect();
    const itemRect = item.getBoundingClientRect();
    if (itemRect.top < listRect.top) {
      list.scrollTop -= listRect.top - itemRect.top;
    } else if (itemRect.bottom > listRect.bottom) {
      list.scrollTop += itemRect.bottom - listRect.bottom;
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'omnibox-everywhere-profile-icon': OmniboxEverywhereProfileIconElement;
  }
}

customElements.define(
    OmniboxEverywhereProfileIconElement.is,
    OmniboxEverywhereProfileIconElement);
