// Linux-only: the reading of the answer of polkit, apart so tests can feed it any reply.
#pragma once

#include "platform/consent.h"

typedef struct _GVariant GVariant;

namespace sill {

// kGiven only for a reply of type ((bba{ss})) whose is_authorized is true; everything else,
// including a null reply, is kRefused. Does not take ownership of `reply`.
Consent ConsentOf(GVariant* reply);

}  // namespace sill
