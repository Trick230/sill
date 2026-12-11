// Linux-only: where the memory pressure notice comes from, and hooks for tests.
#pragma once

#include <string>
#include <string_view>

namespace sill {

// The file to watch for memory pressure: `watch_env` ($MEMORY_PRESSURE_WATCH) when set, else the
// cgroup v2 memory.pressure named by `proc_self_cgroup` (the text of /proc/self/cgroup), else the
// system wide /proc/pressure/memory.
std::string PressurePath(const char* watch_env, std::string_view proc_self_cgroup);

}  // namespace sill

namespace sill::pressure_seam {

// Opens the pressure file and registers the trigger; the fd, or -1 for no notice.
extern int (*open_fn)();

// The poll events that count as pressure. A pipe cannot raise POLLPRI, so tests use POLLIN.
extern short events;

}  // namespace sill::pressure_seam
