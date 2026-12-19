#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DEFAULT_PREFIX="/usr/local"
PREFIX="${LUCY_PREFIX:-$DEFAULT_PREFIX}"
BUILD_DIR="${LUCY_BUILD_DIR:-${ROOT}/build-install}"

if ! command -v cmake >/dev/null 2>&1; then
  echo "CMake is required. Install CMake and a C++17 compiler first." >&2
  exit 1
fi

# If the default system prefix is not writable, install as the current user.
if [[ "$PREFIX" == "$DEFAULT_PREFIX" && ! -w "$DEFAULT_PREFIX" ]]; then
  PREFIX="${HOME}/Applications/Lucy"
  echo "No write access to /usr/local; using the standard per-user application directory $PREFIX instead."
fi

cmake -S "$ROOT" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX"
cmake --build "$BUILD_DIR" --config Release
ctest --test-dir "$BUILD_DIR" --output-on-failure
cmake --install "$BUILD_DIR" --config Release

# Lucy has one optional user config at ~/.lucyrc. Preserve any existing file.
CONFIG_HOME="${HOME}"
if [[ "$(id -u)" -eq 0 && -n "${SUDO_USER:-}" ]] && command -v getent >/dev/null 2>&1; then
  SUDO_HOME="$(getent passwd "$SUDO_USER" | cut -d: -f6)"
  if [[ -n "$SUDO_HOME" && -d "$SUDO_HOME" ]]; then CONFIG_HOME="$SUDO_HOME"; fi
fi
if [[ ! -e "$CONFIG_HOME/.lucyrc" ]]; then
  install -m 0644 "$ROOT/packaging/lucyrc.unix" "$CONFIG_HOME/.lucyrc"
  if [[ "$(id -u)" -eq 0 && -n "${SUDO_USER:-}" ]]; then
    chown "$SUDO_USER:$(id -gn "$SUDO_USER")" "$CONFIG_HOME/.lucyrc"
  fi
  echo "Created user configuration: $CONFIG_HOME/.lucyrc"
fi

cat <<EOF

Lucy 2.1.0 installed successfully.
Binary: $PREFIX/bin/lucy
Paw is a separate tool and is not installed with Lucy Core.
Stdlib: $PREFIX/share/lucy/stdlib
Editors: $PREFIX/share/lucy/editors

Lucy discovers its standard library relative to the executable. User configuration is read
from ~/.lucyrc only. Add the executable directory to PATH:

  export PATH="$PREFIX/bin:$PATH"

Lucy resource overrides are read from the user-home .lucyrc file.
EOF
