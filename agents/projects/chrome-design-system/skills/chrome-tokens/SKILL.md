---
name: chrome-tokens
description: Use this skill when you need to reference Chrome Design System token data or generate a token map.
---

# Chrome Tokens

## Token maps

There is one token map per platform, each mapping Figma design variables and
styles to their equivalent variables, constants, or APIs in Chromium:

- Desktop ([references/tokens_desktop.md](./references/tokens_desktop.md)):
  Figma (`desktop/*`), C++ Views, and WebUI CSS.
- Clank ([references/tokens_clank.md](./references/tokens_clank.md)): Figma
  (`clank/*`) and Android XML/Java resources.
- Bling ([references/tokens_bling.md](./references/tokens_bling.md)): Figma
  (`bling/*`) and iOS Objective-C/SwiftUI/UIKit tokens.

Reference the map for your target platform to translate Figma tokens to code
(for example, finding the CSS variable corresponding to a `desktop/sys/*` Figma
variable, or the `semantic_color_names.h` constant corresponding to a
`bling/sys/*` variable).

## Generating a token map

To generate or refresh a platform's token map, refer to the instructions in
[references/generate-token-map.md](./references/generate-token-map.md).
