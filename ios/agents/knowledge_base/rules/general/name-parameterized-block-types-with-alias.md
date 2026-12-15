---
name: ios/name-parameterized-block-types-with-alias
description: Use a type alias for complex, multi-parameter, or repeated public Objective-C block types where it improves readability, and use ProceduralBlock or ConditionBlock for no-argument void or bool blocks
rubric: readability
severity: should_fix
citations:
  - path: base/ios/block_types.h
    heading: ProceduralBlock
    quote: A generic procedural block type that takes no arguments and returns nothing.
  - path: base/ios/block_types.h
    heading: ConditionBlock
    quote: A block that takes no arguments and returns a bool.
---

**Rule.** Where it improves overall readability, name complex, multi-parameter,
or repeated Objective-C block types in public APIs with a type alias instead of
writing them inline, and give the alias descriptive parameter names. Leave
simple single-argument blocks and private-method block types inline when an
alias would only add indirection. For blocks that take no arguments and return
`void` or `bool`, use `ProceduralBlock` or `ConditionBlock` from
`base/ios/block_types.h` instead of a custom alias. Write aliases with `using`
in Objective-C++, or `typedef` in headers imported by plain Objective-C or
Swift. Overrides and protocol implementations keep the block types that the
system or third-party API declares.

**Why.** An alias defines a complex or repeated block signature and its
parameter names once for the header, implementation, and tests, while avoiding
unnecessary indirection for trivial inline blocks. Readers already know
`ProceduralBlock` and `ConditionBlock` from the rest of the codebase.

## Examples

Bad:

```cpp
// Variant 1: Inline or custom-aliased no-argument void and bool block types.
using DismissCompletion = void (^)(void);
- (void)cancelDownloadWithCompletion:(void (^)())completion;
- (void)dismissWithCompletion:(DismissCompletion)completion;
@property(nonatomic, copy) bool (^readyCondition)(void);

// Variant 2: Complex multi-parameter inline block type in a public header.
- (void)fetchDocumentAtURL:(const GURL&)URL
                completion:(void (^)(const base::FilePath& filePath,
                                     std::optional<base::Time> modifiedAt,
                                     NSError* error))completion;
```

Good:

```cpp
// Variant 1: Standard ProceduralBlock and ConditionBlock from block_types.h.
#import "base/ios/block_types.h"

- (void)cancelDownloadWithCompletion:(ProceduralBlock)completion;
- (void)dismissWithCompletion:(ProceduralBlock)completion;
@property(nonatomic, copy) ConditionBlock readyCondition;

// Variant 2: Type alias with descriptive parameter names.
using DocumentFetchCompletion = void (^)(const base::FilePath& filePath,
                                         std::optional<base::Time> modifiedAt,
                                         NSError* error);
- (void)fetchDocumentAtURL:(const GURL&)URL
                completion:(DocumentFetchCompletion)completion;
```
