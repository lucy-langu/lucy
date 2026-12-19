#!/usr/bin/env sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
BUILD_DIR=${BUILD_DIR:-"$ROOT/build-release-check"}
SQLITE=${LUCY_ENABLE_SQLITE:-OFF}
EXAMPLE_TMP=$(mktemp -d)
cleanup() { rm -rf "$EXAMPLE_TMP"; }
trap cleanup EXIT INT TERM

cmake -S "$ROOT" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release \
  -DLUCY_ENABLE_SQLITE="$SQLITE"
cmake --build "$BUILD_DIR" --parallel
ctest --test-dir "$BUILD_DIR" --output-on-failure

# Execute deterministic examples in an isolated working directory. Network and
# SQLite examples are explicitly conditional and are not silently represented
# as having been verified when their dependencies are unavailable.
for example in "$ROOT"/examples/*.lucy; do
  case "$(basename "$example")" in
    12_http_and_network.lucy)
      echo "SKIP $example (requires external network access)"
      continue
      ;;
    22_sqlite.lucy)
      if [ "$SQLITE" != "ON" ]; then
        echo "SKIP $example (SQLite support is disabled)"
        continue
      fi
      ;;
  esac
  (cd "$EXAMPLE_TMP" && "$BUILD_DIR/lucy" "$example" >/dev/null)
done

printf '\nLucy Core release verification passed (build, CTest, and eligible examples).\n'
printf 'Paw is external and must be verified through external/paw independently.\n'
