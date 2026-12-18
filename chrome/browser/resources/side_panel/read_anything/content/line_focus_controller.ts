// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
import type {VisualBrowserProxy} from '../app/visual_browser_proxy.js';
import {VisualBrowserProxyImpl} from '../app/visual_browser_proxy.js';
import type {Segment} from '../read_aloud/read_aloud_types.js';
import {SpeechController} from '../read_aloud/speech_controller.js';
import {LineFocus} from '../read_anything_webui_enums.mojom-webui.js';
import {hasNoModifiers, isForwardArrow, isLineFocusShortcut, isVerticalArrow} from '../shared/keyboard_util.js';
import {ReadAnythingLogger} from '../shared/read_anything_logger.js';

import {LineFocusModel} from './line_focus_model.js';
import {LineFocusCursorMoveMode, LineFocusNoneMoveMode, LineFocusStaticMoveMode} from './line_focus_move_mode.js';
import type {MoveModeDelegate} from './line_focus_move_mode.js';
import {LineFocusLineStyleMode, LineFocusNoneStyleMode, LineFocusWindowStyleMode} from './line_focus_style_mode.js';
import {LineFocusTextBoundsTracker} from './line_focus_text_bounds_tracker.js';
import {LINE_FOCUS_VALUES, LineFocusMovement, LineFocusStyle, LineFocusType} from './read_anything_types.js';

export interface LineFocusListener {
  // Called when the line focus position has been changed due to a direct,
  // intentional user movement. For example, scrolling or keyboard navigation.
  onLineFocusContentPositionChange(
      newTop: number, newHeight: number, newFocalPoint: number): void;

  // Called when the line focus position has been changed due to an automatic
  // adjustment. For example, changing settings such as font size or line focus
  // type.
  onLineFocusVisualPositionChange(
      newTop: number, newHeight: number, newFocalPoint: number): void;
  onNeedScrollForLineFocus(scrollDiff: number, instant?: boolean): void;
  onNeedScrollToTop(): void;
  onLineFocusModesChanged(): void;
  onScrollBufferForLineFocusChange(needsBuffer: boolean): void;
}

// Coordinates the business logic for managing the line focus feature by
// managing the line focus model and delegating movement and style behaviors
// to specialized strategies.
export class LineFocusController implements MoveModeDelegate {
  private readonly listeners_: LineFocusListener[] = [];
  private speechController_ = SpeechController.getInstance();
  private logger_ = ReadAnythingLogger.getInstance();
  private visualBrowserProxy_: VisualBrowserProxy =
      VisualBrowserProxyImpl.getInstance();

  private textBoundsTracker_: LineFocusTextBoundsTracker;

  constructor(private model_: LineFocusModel = new LineFocusModel()) {
    this.textBoundsTracker_ = new LineFocusTextBoundsTracker(this.model_);
    const styleMode =
        new LineFocusNoneStyleMode(LineFocusStyle.defaultValue(), this.model_);
    this.model_.setCurrentStyleMode(styleMode);
    this.model_.setCurrentMoveMode(new LineFocusNoneMoveMode(
        this.model_, styleMode, this, this.textBoundsTracker_,
        LineFocusMovement.STATIC));
  }

  getCurrentLineFocusType(): LineFocusType {
    if (!this.isEnabled()) {
      return LineFocusType.NONE;
    }
    return this.model_.getCurrentStyleMode().getStyle().type;
  }

  getCurrentLineFocusStyle(): LineFocusStyle {
    return this.model_.getCurrentStyleMode().getStyle();
  }

  getCurrentLineFocusMovement(): LineFocusMovement {
    return this.model_.getCurrentMoveMode().getMovement();
  }

  addListener(listener: LineFocusListener) {
    this.listeners_.push(listener);
  }

  isEnabled(): boolean {
    return this.model_.isSessionActive();
  }

  onKeyDown(e: KeyboardEvent, container: HTMLElement, height: number): boolean {
    const isUnmodifiedVerticalArrow =
        isVerticalArrow(e.key) && hasNoModifiers(e);
    this.model_.setLastKeyWasVerticalArrow(isUnmodifiedVerticalArrow);
    if (isLineFocusShortcut(e)) {
      this.toggle(!this.isEnabled(), container, height);
      this.logger_.logLineFocusToggled(this.isEnabled());
      return true;
    }

    // When caret browsing is on, let the browser handle Up/Down so the text
    // cursor moves; line focus then follows it in onCaretChange().
    if (isUnmodifiedVerticalArrow && !this.speechController_.isSpeechActive() &&
        !this.visualBrowserProxy_.isCaretBrowsingEnabled()) {
      return this.model_.getCurrentMoveMode().snapToNextLine(
          isForwardArrow(e.key));
    }

    return false;
  }

  onCaretChange(caretRect: DOMRect|null) {
    if (caretRect && this.isEnabled() &&
        !this.speechController_.isSpeechActive()) {
      this.model_.getCurrentMoveMode().moveToCaret(caretRect);
    }
  }

  onScroll() {
    this.model_.getCurrentMoveMode().onScroll();
  }

  onScrollEnd(newScrollTop: number) {
    this.model_.getCurrentMoveMode().onScrollEnd(newScrollTop);
  }

  onMouseMove(y: number) {
    if (!this.speechController_.isSpeechActive()) {
      this.model_.getCurrentMoveMode().onMouseMove(y);
    }
  }

  onMouseMoveInToolbar(y: number) {
    if (!this.speechController_.isSpeechActive()) {
      this.model_.getCurrentMoveMode().onMouseMoveInToolbar(y);
    }
  }

  onAllMenusClose() {
    // Notify listeners when all menus close so the visual Line Focus highlight
    // adapts to layout changes made in settings menus (e.g. font size) while
    // not resetting paused speech when changing voices or menu settings.
    if (this.isEnabled()) {
      this.notifyMoveWithVisualPositionChange();
    }
  }

  onWordBoundary(segments: Segment[]) {
    this.model_.getCurrentMoveMode().onWordBoundary(segments);
  }

  onTextLocationsChange(container: HTMLElement, height: number) {
    this.model_.getCurrentMoveMode().onTextLocationsChange(container, height);
  }

  restoreFromPrefs(
      lastEnabledValue: LineFocus, isOn: boolean, container: HTMLElement,
      height: number) {
    const lastEnabled = LINE_FOCUS_VALUES[lastEnabledValue];
    if (lastEnabled) {
      // Skip propagating back to C++ since these values were just restored from
      // prefs.
      this.setStyleAndMovement_(
          lastEnabled.style, lastEnabled.movement, container, height, isOn);
      this.listeners_.forEach(l => l.onLineFocusModesChanged());
    }
  }

  onStyleChange(style: LineFocusStyle, container: HTMLElement, height: number) {
    this.setStyleAndMovement_(
        style, this.getCurrentLineFocusMovement(), container, height,
        this.model_.isSessionActive());
    this.propagateLineFocus_();
  }

  onMovementChange(
      movement: LineFocusMovement, container: HTMLElement, height: number) {
    this.setStyleAndMovement_(
        this.getCurrentLineFocusStyle(), movement, container, height,
        this.model_.isSessionActive());
    this.propagateLineFocus_();
  }

  private setStyleAndMovement_(
      style: LineFocusStyle, movement: LineFocusMovement,
      container: HTMLElement, height: number, isOn: boolean) {
    this.updateStrategies_(style, movement, isOn);
    this.model_.getCurrentMoveMode().onActivated(container, height);
  }

  private updateStrategies_(
      style: LineFocusStyle, movement: LineFocusMovement, isOn: boolean) {
    if (!isOn) {
      const styleMode = new LineFocusNoneStyleMode(style, this.model_);
      this.model_.setCurrentStyleMode(styleMode);
      this.model_.setCurrentMoveMode(new LineFocusNoneMoveMode(
          this.model_, styleMode, this, this.textBoundsTracker_, movement));
      return;
    }

    const styleMode = style.type === LineFocusType.LINE ?
        new LineFocusLineStyleMode(style, this.model_) :
        new LineFocusWindowStyleMode(style, this.model_);
    this.model_.setCurrentStyleMode(styleMode);

    const moveMode = movement === LineFocusMovement.STATIC ?
        new LineFocusStaticMoveMode(
            this.model_, styleMode, this, this.textBoundsTracker_) :
        new LineFocusCursorMoveMode(
            this.model_, styleMode, this, this.textBoundsTracker_);
    this.model_.setCurrentMoveMode(moveMode);
  }

  private propagateLineFocus_() {
    const style = this.getCurrentLineFocusStyle();
    const movement = this.getCurrentLineFocusMovement();
    const lineFocusValue = this.isEnabled() ?
        this.lineFocusToEnumValue_(style, movement) :
        LineFocus.kOff;
    const lastNonDisabledLineFocus =
        this.lineFocusToEnumValue_(style, movement);
    if (lineFocusValue !== null && lastNonDisabledLineFocus !== null) {
      this.visualBrowserProxy_.onLineFocusChanged(
          lineFocusValue, lastNonDisabledLineFocus);
    }
  }

  private lineFocusToEnumValue_(
      style: LineFocusStyle, movement: LineFocusMovement): LineFocus|null {
    const match = Object.values(LINE_FOCUS_VALUES)
                      .find(v => v.style === style && v.movement === movement);
    return match ? match.value : null;
  }

  toggle(isOn: boolean, container: HTMLElement, height: number) {
    if (this.isEnabled() === isOn) {
      return;
    }

    const wasActive = this.model_.isSessionActive();
    // Setting the style and movement and propagating the new value must come
    // *before* ending the session because propagating notifies C++, which also
    // handles logging the session. It checks the current line focus value
    // there first, so if `onSessionEnd()` came first, it would not actually log
    // the session.
    this.setStyleAndMovement_(
        this.getCurrentLineFocusStyle(), this.getCurrentLineFocusMovement(),
        container, height, isOn);
    this.propagateLineFocus_();
    if (!isOn && wasActive) {
      this.onSessionEnd();
    }
    this.listeners_.forEach(l => l.onLineFocusModesChanged());
  }

  // MoveModeDelegate methods.
  notifyMoveWithContentPositionChange(): void {
    this.listeners_.forEach(l => {
      l.onLineFocusContentPositionChange(
          this.model_.getTop(), this.model_.getWindowHeight(),
          this.model_.getFocalPoint());
    });
  }

  notifyMoveWithVisualPositionChange(): void {
    this.listeners_.forEach(l => {
      l.onLineFocusVisualPositionChange(
          this.model_.getTop(), this.model_.getWindowHeight(),
          this.model_.getFocalPoint());
    });
  }

  notifyScroll(scrollDiff: number, instant?: boolean): void {
    this.listeners_.forEach(
        l => l.onNeedScrollForLineFocus(scrollDiff, instant));
  }

  notifyScrollToTop(): void {
    this.listeners_.forEach(l => l.onNeedScrollToTop());
  }

  notifyScrollBuffer(needsBuffer: boolean): void {
    this.listeners_.forEach(
        l => l.onScrollBufferForLineFocusChange(needsBuffer));
  }

  onSessionEnd(): void {
    this.logger_.logLineFocusSession();
  }

  static getInstance(): LineFocusController {
    return instance || (instance = new LineFocusController());
  }

  static setInstance(obj: LineFocusController) {
    instance = obj;
  }
}

let instance: LineFocusController|null = null;
