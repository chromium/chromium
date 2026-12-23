// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/link_example.h"

#include "ui/base/l10n/l10n_util.h"
#include "ui/views/controls/link.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/examples/examples_window.h"
#include "ui/views/examples/grit/views_examples_resources.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view.h"

using l10n_util::GetStringUTF16;
using l10n_util::GetStringUTF8;

namespace views::examples {

LinkExample::LinkExample() = default;

LinkExample::~LinkExample() = default;

void LinkExample::CreateExampleView(View* container) {
  Builder<View>(container)
      .AddChild(CreateExampleLayout().AddChild(
          Builder<Link>()
              .SetText(GetStringUTF16(IDS_LINK_CLICK_PROMPT_LABEL))
              .SetCallback(base::BindRepeating(
                  &PrintStatus,
                  GetStringUTF8(IDS_LINK_CLICK_CONFIRMED_LABEL)))))
      .BuildChildren();
}

}  // namespace views::examples
