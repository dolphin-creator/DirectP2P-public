#!/usr/bin/env python3
"""Check that a caller-supplied DMA address lies in a caller-supplied PCI BAR.

Usage: check_aperture.py AMD_BDF DMA_HEX
The same values can be supplied through DP2P_AMD_BDF and DP2P_DMA_ADDRESS.
This helper only reads lspci output; it does not access a GPU or write a device.
"""
import os
import re
import subprocess
import sys

bdf = sys.argv[1] if len(sys.argv) > 1 else os.environ.get("DP2P_AMD_BDF", "")
dma_text = sys.argv[2] if len(sys.argv) > 2 else os.environ.get("DP2P_DMA_ADDRESS", "")
if not bdf or not dma_text:
    print("usage: check_aperture.py AMD_BDF DMA_HEX", file=sys.stderr)
    sys.exit(2)
try:
    dma = int(dma_text, 0)
except ValueError:
    print("invalid DMA address: %s" % dma_text, file=sys.stderr)
    sys.exit(2)
out = subprocess.run(["lspci", "-vv", "-s", bdf], capture_output=True, text=True).stdout
m = re.search(r"Region 0: Memory at ([0-9a-f]+).*?\\[size=(\\d+)([GMK])", out, re.S)
if not m:
    print("Region 0 not readable:", out[:200])
    sys.exit(1)
base = int(m.group(1), 16)
mult = {"G": 1 << 30, "M": 1 << 20, "K": 1 << 10}[m.group(3)]
size = int(m.group(2)) * mult
inside = base <= dma < base + size
print("Region0 base %s size %d GiB" % (hex(base), size >> 30))
print("DMA %s -> inside aperture: %s | offset in BAR: %s" %
      (hex(dma), inside, hex(dma - base)))
sys.exit(0 if inside else 3)
