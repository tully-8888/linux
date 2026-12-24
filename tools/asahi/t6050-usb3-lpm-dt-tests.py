#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Verify that every enabled T6050 USB host with a SuperSpeed PHY allows USB3 link PM.

dwc3 hands "usb3-lpm-capable" to its xHCI only when the controller's node has
snps,usb3_lpm_capable. Without it xhci leaves XHCI_LPM_SUPPORT clear, and the USB core
keeps every SuperSpeed link of that host in U0.
"""

import argparse
from pathlib import Path
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
# Every T6050 board on the shared controller nodes. J775c still has copies of its own.
BOARDS = (
    "t6050-j714c",
    "t6050-j714s",
    "t6050-j716c",
    "t6050-j716s",
    "t6050-j775d",
    "t6050-j873s",
    "t6050-k114c",
    "t6050-k114s",
    "t6050-k116c",
    "t6050-k116s",
)
PROP = "snps,usb3_lpm_capable"


def nodes(blob):
    """Every node of a flattened tree as (path, properties).

    fdtget takes "/soc" for the first "/soc@<address>" of these trees.
    """
    magic, _, structs, strings = struct.unpack_from(">4I", blob)
    assert magic == 0xd00dfeed, "not a flattened device tree"
    path, stack, found, pos = [], [], [], structs
    while True:
        token, = struct.unpack_from(">I", blob, pos)
        pos += 4
        if token == 1:      # FDT_BEGIN_NODE
            end = blob.index(b"\0", pos)
            path.append(blob[pos:end].decode())
            found.append(("/".join(path) or "/", {}))
            stack.append(found[-1][1])
            pos = (end + 4) & ~3
        elif token == 2:    # FDT_END_NODE
            path.pop()
            stack.pop()
        elif token == 3:    # FDT_PROP
            size, name = struct.unpack_from(">2I", blob, pos)
            name = blob[strings + name:blob.index(b"\0", strings + name)].decode()
            stack[-1][name] = blob[pos + 8:pos + 8 + size]
            pos += (8 + size + 3) & ~3
        elif token == 9:    # FDT_END
            return found


def compile_dtb(tree, output, dtc, board, mutation):
    source = tree / "arch/arm64/boot/dts/apple" / f"{board}.dts"
    suffix = f"-{mutation}" if mutation else ""
    dtb = output / f"{board}{suffix}.dtb"
    text = subprocess.check_output([
        "cpp", "-nostdinc", "-undef", "-D__DTS__",
        "-I", str(tree / "scripts/dtc/include-prefixes"),
        "-x", "assembler-with-cpp", str(source),
    ]).decode("utf-8")

    if mutation == "drop-atc1-lpm":
        text += f"\n&usb_drd1 {{ /delete-property/ {PROP}; }};\n"
    elif mutation == "drop-atc0-lpm":
        text += f"\n&usb_drd0 {{ /delete-property/ {PROP}; }};\n"

    subprocess.run([dtc, "-@", "-q", "-I", "dts", "-O", "dtb", "-o", str(dtb)],
                   input=text.encode("utf-8"), check=True)
    return dtb


def strings(prop):
    return prop.decode().split("\0")[:-1]


def check_dtb(dtb):
    checked = []
    for path, props in nodes(dtb.read_bytes()):
        if "apple,t6050-dwc3" not in strings(props.get("compatible", b"")):
            continue
        if strings(props.get("status", b"okay\0")) != ["okay"]:
            continue
        if "usb3-phy" not in strings(props.get("phy-names", b"")):
            continue
        if PROP not in props:
            raise AssertionError(f"{dtb.name}: {path} has no {PROP}")
        checked.append(path.rsplit("/", 1)[1])
    if not checked:
        raise AssertionError(f"{dtb.name}: no enabled USB host with a SuperSpeed PHY")
    return checked


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tree", type=Path, default=ROOT)
    parser.add_argument("--dtc", required=True)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--mutation", choices=("drop-atc1-lpm", "drop-atc0-lpm"))
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    tree = args.tree.resolve()

    try:
        for board in BOARDS:
            checked = check_dtb(compile_dtb(tree, args.output, args.dtc, board, args.mutation))
            print(f"{board}: USB3 link PM on {', '.join(checked)} PASS", flush=True)
    except AssertionError as exc:
        print(f"Assertion failed: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
