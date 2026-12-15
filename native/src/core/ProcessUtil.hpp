#pragma once

#include <string>
#include <vector>

namespace dn {

// Shared POSIX process helpers (replaces duplicated double-fork/popen logic across services).
namespace proc {

// Returns true if executable `name` is found in $PATH (no shell fork needed).
bool commandExists(const std::string& name);

// Double-fork detached execution of `argv` (zero zombies, stdio redirected to /dev/null).
void spawnDetached(const std::vector<std::string>& argv);

// Double-fork detached execution of `/bin/sh -c <script>` with optional positional args ($1, $2, ...).
void spawnDetachedSh(const std::string& script, const std::vector<std::string>& args = {});

// Convenience wrapper: `xdg-open <pathOrUrl>` detached.
void openDetached(const std::string& pathOrUrl);

} // namespace proc

} // namespace dn
