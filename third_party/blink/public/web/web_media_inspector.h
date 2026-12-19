// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_PUBLIC_WEB_WEB_MEDIA_INSPECTOR_H_
#define THIRD_PARTY_BLINK_PUBLIC_WEB_WEB_MEDIA_INSPECTOR_H_

#include <memory>
#include <vector>

#include "base/time/time.h"
#include "third_party/blink/public/platform/web_string.h"

namespace blink {

// These types should look exactly like the types defined in
// browser_protocol.pdl.
struct InspectorPlayerMessage {
  enum class Level { kError, kWarning, kInfo, kDebug };
  Level level;
  WebString message;
};
using InspectorPlayerMessages = std::vector<InspectorPlayerMessage>;

struct InspectorPlayerProperty {
  WebString name;
  WebString value;
};
using InspectorPlayerProperties = std::vector<InspectorPlayerProperty>;

struct InspectorPlayerEvent {
  base::TimeTicks timestamp;
  WebString value;
};
using InspectorPlayerEvents = std::vector<InspectorPlayerEvent>;

struct InspectorPlayerError {
  struct Data {
    WebString name;
    WebString value;
  };
  struct SourceLocation {
    WebString filename;
    int line_number;
  };
  WebString group;
  int code;
  WebString message;
  std::vector<SourceLocation> stack;
  std::vector<InspectorPlayerError> caused_by;
  std::vector<Data> data;
};
using InspectorPlayerErrors = std::vector<InspectorPlayerError>;

class MediaInspectorContext {
 public:
  // Weak handle to a `MediaInspectorContext` whose underlying implementation
  // may be garbage collected independently of embedders.
  //
  // Thread affinity: Must be created, dereferenced via `Get()`, and destroyed
  // on the thread owning the underlying context.
  class WeakHandle {
   public:
    virtual ~WeakHandle() = default;

    // Returns the underlying `MediaInspectorContext` if still alive, or
    // `nullptr` if it has been collected / destroyed.
    virtual MediaInspectorContext* Get() const = 0;
  };

  virtual std::unique_ptr<WeakHandle> CreateWeakHandle() = 0;

  // Returns a unique string ID for a new player.
  virtual WebString CreatePlayer() = 0;

  virtual void DestroyPlayer(const WebString& player_id) = 0;

  // Associates a player with its owner DOM node.
  // A `dom_node_id` of 0 means the player is not associated with a DOM node.
  virtual void SetDomNodeIdForPlayer(const WebString& player_id,
                                     int dom_node_id) = 0;

  virtual void NotifyPlayerEvents(WebString player_id,
                                  const InspectorPlayerEvents&) = 0;
  virtual void NotifyPlayerErrors(WebString player_id,
                                  const InspectorPlayerErrors&) = 0;
  virtual void NotifyPlayerMessages(WebString player_id,
                                    const InspectorPlayerMessages&) = 0;
  virtual void SetPlayerProperties(WebString player_id,
                                   const InspectorPlayerProperties&) = 0;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_PUBLIC_WEB_WEB_MEDIA_INSPECTOR_H_
