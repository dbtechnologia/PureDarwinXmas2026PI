#!/usr/bin/env bash
# Validate the pinned firmware DTBs shipped in the Pi bootstrap image.
# This checks board identity and physical RAM declaration only. It does NOT
# infer XNU-usable RAM from /memory: EFI reservations, VideoCore carve-outs,
# framebuffer and the loader's contiguous-window policy must be audited
# separately against a captured EFI memory map.
set -Eeuo pipefail

firmware_dir="${1:-build/raspberrypi-firmware}"
command -v fdtget >/dev/null 2>&1 || {
    echo "error: fdtget (device-tree-compiler) is required" >&2
    exit 1
}
[[ -d "$firmware_dir" ]] || {
    echo "error: firmware directory not found: $firmware_dir" >&2
    exit 1
}

validate_dtb() {
    local file="$1" expected="$2" path="$firmware_dir/$1"
    [[ -s "$path" ]] || {
        echo "error: required firmware DTB missing/empty: $path" >&2
        return 1
    }

    local compatible model memory
    compatible="$(fdtget -t s "$path" / compatible)"
    model="$(fdtget -t s "$path" / model)"
    memory="$(fdtget -t x "$path" /memory@0 reg)"
    [[ " $compatible " == *" $expected "* ]] || {
        echo "error: $file compatible mismatch: $compatible (expected $expected)" >&2
        return 1
    }
    # Firmware repository DTBs are templates: some boards (notably Pi 2B)
    # ship /memory@0/reg as <0 0> and start.elf fills the real RAM size when
    # it constructs the runtime FDT. Validate the template shape here; the
    # actual RAM map must be checked against the FDT handed to EFI at runtime.
    case "$memory" in
        "0 0"|"0 40000000") ;;
        *)
            echo "error: $file declares unsupported /memory@0/reg template: '$memory' (expected base 0 and either dynamic size 0 or 0x40000000)" >&2
            return 1
            ;;
    esac
    printf 'PASS %-30s model="%s" compatible="%s" RAM-template=%s\n' "$file" "$model" "$compatible" "$memory"
}

validate_dtb bcm2710-rpi-2-b.dtb raspberrypi,2-model-b-rev2
validate_dtb bcm2710-rpi-3-b.dtb raspberrypi,3-model-b
validate_dtb bcm2710-rpi-3-b-plus.dtb raspberrypi,3-model-b-plus

echo "DTB identity/RAM declarations validated. EFI/XNU usable-memory reconciliation remains a separate runtime gate."
