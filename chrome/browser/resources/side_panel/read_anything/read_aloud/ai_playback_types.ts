// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

export enum AiFeedbackState {
  NONE = 'none',
  THUMBS_UP = 'thumbs-up',
  THUMBS_DOWN = 'thumbs-down',
}

// LINT.IfChange(AiNegativeFeedbackReason)
export enum AiNegativeFeedbackReason {
  NOT_FACTUALLY_CORRECT = 'not-factually-correct',
  BAD_VOICE = 'bad-voice',
  NOT_ENGAGING = 'not-engaging',
  OFFENSIVE = 'offensive-content',
  TECHNICAL_ISSUE = 'technical-issue',
}
// LINT.ThenChange(//chrome/renderer/accessibility/read_anything/read_anything_app_controller.cc:AiPlaybackNegativeFeedbackReason)
