#!/usr/bin/env sh
# Low-memory launcher for dynamic-notch Quickshell config.
# - MALLOC_ARENA_MAX=2: limit per-thread glibc heap arenas
# - GLIBC_TUNABLES=glibc.malloc.hugetlb=0: disable 2MB THP bloat in malloc

DIR="$(cd "$(dirname "$0")/.." && pwd)"

export MALLOC_ARENA_MAX="${MALLOC_ARENA_MAX:-2}"
export GLIBC_TUNABLES="${GLIBC_TUNABLES:-glibc.malloc.hugetlb=0:glibc.malloc.trim_threshold=65536:glibc.malloc.top_pad=65536}"

exec qs -p "$DIR" "$@"
