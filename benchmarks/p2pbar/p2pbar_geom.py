#!/usr/bin/env python3
# p2pbar_geom.py — S1 probe : geometrie E_<grid>_<bx> choisie par le fork x51v
# pour differentes tailles de tenseur (d1a scelle E_128_32 sur 16384 int32).
# Lit seulement le PTX d'entree (hook sans remplacement) — aucun kernel custom.
import os, sys, re
os.environ["DEV"] = "NV"
os.environ["CACHELEVEL"] = "0"
if os.environ.get("DP2P_TINYGRAD_PATH"):
    sys.path.insert(0, os.environ["DP2P_TINYGRAD_PATH"])
import numpy as np, tinygrad
from tinygrad import Tensor, Device
import tinygrad.runtime.ops_nv as onv
from tinygrad.renderer.ptx import PTXRenderer
onv.NVDevice.renderers = [PTXRenderer]
from tinygrad.runtime.support.compiler_cuda import NVPTXCompiler

print("TG file:", tinygrad.__file__)
_orig = NVPTXCompiler.compile_cached
def patched(self, src):
    m = re.search(r"\.visible\s+\.entry\s+(\w+)", src)
    mm = re.search(r"\.maxntid\s+(\d+)", src)
    print("ENTRY %s maxntid %s" % (m.group(1) if m else "?", mm.group(1) if mm else "?"), flush=True)
    return _orig(self, src)
NVPTXCompiler.compile_cached = patched

d = Device["NV"]
for sz in (1024, 2048, 4096, 16384, 65536, 262144):
    t = Tensor(np.zeros(sz, dtype=np.int32))
    b = (t + 7)
    try:
        b.realize()
        print("SZ %d realized OK" % sz, flush=True)
    except Exception as e:
        print("SZ %d KO %s" % (sz, e), flush=True)
# tentative de geometrie forcee via AST custom (si le fork l'accepte)
try:
    from tinygrad.uop.ops import UOp, Ops
    from tinygrad.codegen.kernel import Kernel  # presence seulement
    print("kernel module OK")
except Exception as e:
    print("kernel module import KO:", e)
sys.exit(0)
