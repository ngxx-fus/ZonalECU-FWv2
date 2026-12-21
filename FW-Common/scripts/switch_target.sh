#!/bin/sh
#
# Switch ESP-IDF build target between esp32 and esp32s3 cleanly.
#
# Usage:
#   ./FW-Common/scripts/switch_target.sh <esp32|esp32s3>
#

set -eu

if [ "$#" -ne 1 ]; then
    echo "Usage: $0 <esp32|esp32s3>" >&2
    exit 1
fi

TARGET="$1"
case "$TARGET" in
    esp32|esp32s3)
        ;;
    *)
        echo "Error: Target must be 'esp32' or 'esp32s3' (got '$TARGET')." >&2
        exit 1
        ;;
esac

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
FW_ESP_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/../../FW-ESP" && pwd)

cd "$FW_ESP_DIR"
rm -f sdkconfig sdkconfig.old
exec idf.py set-target "$TARGET"
