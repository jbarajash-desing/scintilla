#!/usr/bin/env python3
"""Prueba la logica de decision (firmware/esp32-s3/main/intent.c) en el PC.
Uso: python3 tests/test_intent.py     (requiere gcc)
"""
import ctypes, subprocess, tempfile, os
import numpy as np

SRC = os.path.join(os.path.dirname(__file__), "..", "firmware", "esp32-s3", "main", "intent.c")
LIB = os.path.join(tempfile.mkdtemp(), "libintent.so")
subprocess.run(["gcc", "-shared", "-fPIC", "-o", LIB, SRC], check=True)
L = ctypes.CDLL(LIB)

class Cfg(ctypes.Structure):
    _fields_ = [("min_conf", ctypes.c_float * 3), ("confirm", ctypes.c_int * 3)]

L.intent_update.restype = ctypes.c_int
L.intent_update.argtypes = [ctypes.POINTER(ctypes.c_float)]
L.intent_update_ei.restype = ctypes.c_int
L.intent_update_ei.argtypes = [ctypes.POINTER(ctypes.c_float)]
L.intent_init.argtypes = [ctypes.POINTER(Cfg)]
L.intent_config_default.argtypes = [ctypes.POINTER(Cfg)]

R, B, T = 0, 1, 2
NONE, POS, NEG = 0, 1, 2

def P(cls, conf=0.9):
    p = np.full(3, (1 - conf) / 2); p[cls] = conf; return p

def run(seq):
    c = Cfg(); L.intent_config_default(ctypes.byref(c)); L.intent_init(ctypes.byref(c))
    return [L.intent_update((ctypes.c_float * 3)(*p)) for p in seq]

# 1) biceps: arranca en la 4a ventana y aguanta una ventana dudosa
r = run([P(R)] * 2 + [P(B)] * 5 + [P(R)] + [P(B)] * 4 + [P(R)] * 5)
assert r[:5] == [NONE] * 5 and r[5] == POS and r.count(POS) >= 6

# 2) confianza baja no cuenta
assert set(run([P(B, 0.7)] * 10)) == {NONE}

# 3) triceps
assert run([P(T)] * 5) == [NONE, NONE, NONE, NEG, NEG]

# 4) mapeo desde Edge Impulse [biceps, reposo, triceps]
c = Cfg(); L.intent_config_default(ctypes.byref(c)); L.intent_init(ctypes.byref(c))
ei_biceps = (ctypes.c_float * 3)(0.95, 0.03, 0.02)
out = [L.intent_update_ei(ei_biceps) for _ in range(4)]
assert out == [NONE, NONE, NONE, POS]

print("intent.c (3 clases): todas las pruebas OK")
