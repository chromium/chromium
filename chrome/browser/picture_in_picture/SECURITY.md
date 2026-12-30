# Picture-in-Picture & Media UI Security Bug Routing

This file defines security bug routing guidance for Chromium's
Picture-in-Picture and Media UI directories. Any threat-model or scope guidance
in parent `SECURITY.md` files continues to apply.

## Scope

This routing policy applies to:

* **Picture-in-Picture:**
  [/chrome/browser/picture_in_picture/](/chrome/browser/picture_in_picture/),
  [/chrome/browser/ui/views/overlay/](/chrome/browser/ui/views/overlay/),
  [/chrome/browser/ui/views/picture_in_picture/](/chrome/browser/ui/views/picture_in_picture/),
  [/content/browser/picture_in_picture/](/content/browser/picture_in_picture/),
  [/third_party/blink/renderer/modules/picture_in_picture/](/third_party/blink/renderer/modules/picture_in_picture/), and
  [/third_party/blink/renderer/modules/document_picture_in_picture/](/third_party/blink/renderer/modules/document_picture_in_picture/)
* **Global Media Controls & Media UI:**
  [/components/global_media_controls/](/components/global_media_controls/),
  [/chrome/browser/ui/global_media_controls/](/chrome/browser/ui/global_media_controls/),
  [/chrome/browser/ui/views/global_media_controls/](/chrome/browser/ui/views/global_media_controls/),
  [/components/browser_ui/media/](/components/browser_ui/media/),
  [/chrome/browser/resources/media/](/chrome/browser/resources/media/), and
  [/chrome/browser/glic/media/](/chrome/browser/glic/media/)

## Assignment & Load Balancing

To avoid overloading individual engineers listed in single-owner `OWNERS` files
or recent git history, route security issues in these directories across the
maintainers below:

0. `ahmedmoussa@google.com`
1. `bkeen@google.com`
2. `evliu@google.com`
3. `liberato@chromium.org`
4. `steimel@chromium.org`
5. `yrw@chromium.org`

When selecting an assignee:

1. Start with the ordered pool above.
2. Exclude anyone who is currently or soon out of office (using an availability
   or out-of-office lookup tool if available), preserving the order above. If no
   engineers remain or availability cannot be checked, fall back to the full
   pool.
3. Let `N` be the number of engineers in the resulting list, and let `D` be the
   last two digits of the numeric issue ID (for example, `D = 85` for issue
   `123456785`).
4. Pick the single 0-indexed engineer at `D mod N`.
5. Assign the issue directly to that single engineer and leave CCs empty (do not
   CC the rest of the maintainers or add other owners from `OWNERS` files).
