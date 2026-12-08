// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_EXAMPLES_CREATE_EXAMPLES_H_
#define UI_VIEWS_EXAMPLES_CREATE_EXAMPLES_H_

#include "ui/views/examples/example_descriptor.h"
#include "ui/views/examples/views_examples_export.h"

namespace views::examples {

// Returns the descriptors for the default set of examples. No example is
// instantiated by this call.
VIEWS_EXAMPLES_EXPORT ExampleDescriptorVector CreateExampleDescriptors();

}  // namespace views::examples

#endif  // UI_VIEWS_EXAMPLES_CREATE_EXAMPLES_H_
