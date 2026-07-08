#!/bin/bash
SRC="/mnt/hgfs/share"
DST="/source/rootfs/app"

echo "sync: $SRC -> $DST"

declare -A last_mtime

while true; do
    for f in "$SRC"/*; do
        [ ! -f "$f" ] && continue
        base=$(basename "$f")
        target="$DST/$base"
        # 跳过目录和大文件
        [[ "$base" == *.tmp ]] && continue
        [[ "$base" == *.iso ]] && continue
        [[ "$base" == *.tar.* ]] && continue

        mtime=$(stat -c %Y "$f" 2>/dev/null)
        if [ "${last_mtime[$base]}" != "$mtime" ]; then
            cp "$f" "$target" 2>/dev/null && chmod 755 "$target" 2>/dev/null
            echo "$(date +%H:%M:%S) $base"
            last_mtime[$base]=$mtime
        fi
    done
    sleep 1
done
