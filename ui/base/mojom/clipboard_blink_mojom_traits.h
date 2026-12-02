// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_BASE_MOJOM_CLIPBOARD_BLINK_MOJOM_TRAITS_H_
#define UI_BASE_MOJOM_CLIPBOARD_BLINK_MOJOM_TRAITS_H_

#include "base/notreached.h"
#include "build/build_config.h"
#include "third_party/blink/public/mojom/clipboard/clipboard.mojom-shared.h"
#include "ui/base/clipboard/clipboard_buffer.h"

namespace mojo {

template <>
struct EnumTraits<blink::mojom::ClipboardBuffer, ui::ClipboardBuffer> {
  static blink::mojom::ClipboardBuffer ToMojom(ui::ClipboardBuffer buffer) {
    switch (buffer) {
      case ui::ClipboardBuffer::kCopyPaste:
        return blink::mojom::ClipboardBuffer::kStandard;
      case ui::ClipboardBuffer::kSelection:
#if BUILDFLAG(IS_OZONE) && !BUILDFLAG(IS_CHROMEOS)
        return blink::mojom::ClipboardBuffer::kSelection;
#else
        break;
#endif
      case ui::ClipboardBuffer::kDrag:
        // kDrag has no mojom equivalent and is never produced by FromMojom().
        break;
    }
    NOTREACHED();
  }

  static ui::ClipboardBuffer FromMojom(blink::mojom::ClipboardBuffer buffer) {
    switch (buffer) {
      case blink::mojom::ClipboardBuffer::kStandard:
        return ui::ClipboardBuffer::kCopyPaste;
#if BUILDFLAG(IS_OZONE) && !BUILDFLAG(IS_CHROMEOS)
      case blink::mojom::ClipboardBuffer::kSelection:
        return ui::ClipboardBuffer::kSelection;
#endif
    }
    NOTREACHED();
  }
};

}  // namespace mojo

#endif  // UI_BASE_MOJOM_CLIPBOARD_BLINK_MOJOM_TRAITS_H_
