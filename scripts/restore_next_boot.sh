#!/bin/sh

get_swhash() {
    out=$(
        echo "protected\; DeviceInfo.GetSoftwareVersionHash()" | xargs ba-cli 2>/dev/null |
            awk '
            /DeviceInfo\.GetSoftwareVersionHash\(\) returned/ { grab = 1; next }
            grab {
                if (match($0, /"[^"]*"/)) {
                    s = substr($0, RSTART + 1, RLENGTH - 2)
                    print s
                    exit 0
                }
            }
            END { if (!grab) exit 1 }
        '
    ) || return 1

    out=$(printf '%s' "$out" | tr -d '\n')
    out=$(printf '%s' "$out" | tr -d '[:space:]')
    printf %s "$out"
}

#reset hash
ba-cli "protected; DeviceInfo.SetSoftwareVersionHash()"
sync

prev=$(get_swhash 2>/dev/null || true)

ba-cli "protected; DeviceInfo.SetSoftwareVersionHash(forceRestore = true)"
sync

cur=$(get_swhash 2>/dev/null || true)

if [ "$cur" != "$prev" ]; then
    exit 0
else
    exit 1
fi
