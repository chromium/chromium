---
name: ios/spell-out-identifier-names
description: Spell out abbreviations and acronyms in Objective-C and C++ identifiers outside unit tests instead of clipping words or inventing shorthand
rubric: readability
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Style and Reference Guides
    quote: Code in `//ios/` follows these upstream style and engineering guides except where noted in this document
---

**Rule.** Spell out abbreviations and acronyms in Objective-C and C++
identifiers outside unit tests (including parameters, ivars, members, and local
variables) instead of clipping words or inventing shorthand. Do not clip words
(`Nav`, `Doc`, `cfg`, `cred`, `Notif`) or invent initialisms (`fsp`). Only
abbreviations and acronyms standard across the computing industry (such as
`URL`, `ID`, `HTML`, `min`/`max`) and loop counters such as `i` are acceptable,
not team-, project-, or Google-internal ones. Do not treat widespread use in the
codebase (such as `BVC` or `IPH`) as evidence that an acronym or abbreviation is
standard.

**Why.** The Google Objective-C and C++ style guides favor descriptive names
over brevity. A spelled-out name tells a new reader what it refers to, and a
search for `credential` finds every identifier built on that word. See
`ios/best_practices.md#style-and-reference-guides`.

## Examples

Bad:

```cpp
// Variant 1: Abbreviated function, property, and parameter names.
web::NavigationItem* GetNavItem(web::WebState* web_state);

@property(nonatomic, assign) BOOL shouldShowNotif;
- (void)applyConfiguration:(FooConfiguration*)cfg
               forDocument:(FooDocumentItem*)doc;

// Variant 2: Abbreviated ivar, member, and local variable names.
raw_ptr<FooCredentialService> _credService;
raw_ptr<FooNavigationContext> nav_ctx_;

const FooStorageProvider* fsp = service->GetDefaultProvider();
FooDocumentItem* docItem = base::apple::ObjCCast<FooDocumentItem>(item);
```

Good:

```cpp
// Variant 1: Spelled-out function, property, and parameter names.
web::NavigationItem* GetNavigationItem(web::WebState* web_state);

@property(nonatomic, assign) BOOL shouldShowNotification;
- (void)applyConfiguration:(FooConfiguration*)configuration
               forDocument:(FooDocumentItem*)document;

// Variant 2: Spelled-out ivar, member, and local variable names.
raw_ptr<FooCredentialService> _credentialService;
raw_ptr<FooNavigationContext> navigation_context_;

const FooStorageProvider* storageProvider = service->GetDefaultProvider();
FooDocumentItem* documentItem = base::apple::ObjCCast<FooDocumentItem>(item);
```
