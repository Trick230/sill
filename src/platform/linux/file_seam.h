// Linux-only hooks that let tests force the paths of the file layer that are hard to reach.
#pragma once

namespace sill::file_seam {

// The call that makes the backup link in WriteFileAtomic.
extern int (*link_fn)(const char*, const char*);

}  // namespace sill::file_seam
