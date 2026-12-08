// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_EXAMPLES_EXAMPLE_DESCRIPTOR_H_
#define UI_VIEWS_EXAMPLES_EXAMPLE_DESCRIPTOR_H_

#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "ui/views/examples/example_base.h"
#include "ui/views/examples/views_examples_export.h"

namespace views::examples {

// Title of an example: either the IDS_* message ID of the title, which is only
// resolved when the title is needed, or the title itself.
class VIEWS_EXAMPLES_EXPORT ExampleTitle {
 public:
  explicit ExampleTitle(int title_id);
  explicit ExampleTitle(std::string title);
  ExampleTitle(const ExampleTitle&);
  ExampleTitle& operator=(const ExampleTitle&);
  ExampleTitle(ExampleTitle&&) noexcept;
  ExampleTitle& operator=(ExampleTitle&&) noexcept;
  ~ExampleTitle();

  // Returns the title. Resolving a message ID requires the ResourceBundle, so
  // this should only be called when the title is needed (e.g. when the
  // examples window is shown).
  std::string Get() const;

 private:
  std::variant<int, std::string> title_;
};

// Lightweight description of an example. The example itself is only created,
// through `create_fn`, when it's needed (e.g. when the user selects it).
struct VIEWS_EXAMPLES_EXPORT ExampleDescriptor {
  using CreateFn = base::RepeatingCallback<std::unique_ptr<ExampleBase>()>;

  ExampleDescriptor(ExampleTitle title, CreateFn create_fn);
  ExampleDescriptor(const ExampleDescriptor&);
  ExampleDescriptor& operator=(const ExampleDescriptor&);
  ExampleDescriptor(ExampleDescriptor&&) noexcept;
  ExampleDescriptor& operator=(ExampleDescriptor&&) noexcept;
  ~ExampleDescriptor();

  // Title of the example. Must match ExampleBase::example_title() of the
  // created instance.
  ExampleTitle title;

  // Creates a new instance of the example. May be run more than once (e.g. to
  // re-create the example), but at most one instance of an example should
  // exist at any time.
  CreateFn create_fn;
};

using ExampleVector = std::vector<ExampleDescriptor>;

// Factory for examples that have a default constructor, for use with
// base::BindRepeating() in an ExampleDescriptor.
template <typename T>
std::unique_ptr<ExampleBase> MakeExample() {
  return std::make_unique<T>();
}

// Creates a descriptor for example class `T` whose title is the message with
// ID `title_id`. The title must match the title the example passes to
// ExampleBase. By default the example is created with std::make_unique<T>();
// pass `create_fn` for examples whose constructor takes arguments.
template <typename T>
ExampleDescriptor MakeExampleDescriptor(
    int title_id,
    ExampleDescriptor::CreateFn create_fn =
        base::BindRepeating(&MakeExample<T>)) {
  return ExampleDescriptor(ExampleTitle(title_id), std::move(create_fn));
}

// Same as above, for an example whose title is the string `title`.
template <typename T>
ExampleDescriptor MakeExampleDescriptor(
    std::string title,
    ExampleDescriptor::CreateFn create_fn =
        base::BindRepeating(&MakeExample<T>)) {
  return ExampleDescriptor(ExampleTitle(std::move(title)),
                           std::move(create_fn));
}

}  // namespace views::examples

#endif  // UI_VIEWS_EXAMPLES_EXAMPLE_DESCRIPTOR_H_
