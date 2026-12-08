// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {LhsChipIdentifier} from './toolbar_ui_api_data_model.mojom-webui.js';

export interface PermissionChipDelegate {
  onChipClicked(
      identifier: LhsChipIdentifier, isPointer: boolean,
      stateToken: number): void;
  onChipPointerEntered(identifier: LhsChipIdentifier): void;
  onChipPointerExited(identifier: LhsChipIdentifier): void;
  onChipMousePressed(identifier: LhsChipIdentifier, isMiddleClick?: boolean):
      void;
  onChipExpandAnimationEnded(identifier: LhsChipIdentifier): void;
  onChipCollapseAnimationEnded(identifier: LhsChipIdentifier): void;
  // Optional, since only the main toolbar uses chip focus, for pane traversal.
  onChipFocusChanged?(identifier: LhsChipIdentifier, focused: boolean): void;
}
