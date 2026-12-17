// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/textarea_example.h"

#include "ui/base/l10n/l10n_util.h"
#include "ui/views/controls/textarea/textarea.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/examples/grit/views_examples_resources.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"

namespace views::examples {

TextareaExample::TextareaExample() {}

void TextareaExample::CreateExampleView(View* container) {
  constexpr char16_t kLongText[] =
      u"Lorem ipsum dolor sit amet, consectetur adipisicing elit, sed do "
      u"eiusmod tempor incididunt ut labore et dolore magna aliqua. Ut enim ad "
      u"minim veniam, quis nostrud exercitation ullamco laboris nisi ut "
      u"aliquip ex ea commodo consequat.\nDuis aute irure dolor in "
      u"reprehenderit in voluptate velit esse cillum dolore eu fugiat nulla "
      u"pariatur.\n\nExcepteur sint occaecat cupidatat non proident, sunt in "
      u"culpa qui officia deserunt mollit anim id est laborum.";
  Builder<View>(container)
      .AddChild(CreateFillingExampleLayout().AddChild(
          Builder<Textarea>()
              .SetText(kLongText)
              .SetAccessibleName(l10n_util::GetStringUTF16(IDS_TEXTAREA_NAME))
              .SetProperty(kBoxLayoutFlexKey, BoxLayoutFlexSpecification())))
      .BuildChildren();
}

}  // namespace views::examples
