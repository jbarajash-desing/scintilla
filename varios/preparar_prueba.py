#!/usr/bin/env python3
"""Normaliza TestReposo.csv para probarlo en Edge Impulse.

Uso:  python3 preparar_prueba.py ml/data/raw/TestReposo.csv [reposo|mvc]
"""
import sys
import numpy as np
import pandas as pd

ruta = sys.argv[1]
norm = sys.argv[2] if len(sys.argv) > 2 else "reposo"

# Se grabó con los pines viejos: emg1 era tríceps y emg2 bíceps. Se voltea.
x = pd.read_csv(ruta)[["emg2", "emg1"]].to_numpy(dtype=float)

def suavizar(s):  # media móvil de 250 ms
    return np.column_stack([np.convolve(s[:, i], np.ones(50) / 50, mode="valid") for i in range(2)])

reposo = x[200:1800]  # segundos 1 a 9
base = np.median(reposo, axis=0)
escala = np.maximum(np.percentile(suavizar(reposo), 95, axis=0) - base, 10)
if norm == "mvc":  # solo hay contracción de bíceps (segundos 11 a 20)
    escala[0] = max(np.percentile(suavizar(x[2200:]), 95, axis=0)[0] - base[0], 10)
    escala[1] = 1000  # provisional: la grabación no tiene tríceps máximo (S05B/T: 870 a 1054)

y = (100 * np.maximum(0, x - base) / escala).round().astype(int)
salida = f"prueba_{norm}.csv"
pd.DataFrame({"timestamp": np.arange(len(y)) * 5, "emg1": y[:, 0], "emg2": y[:, 1]}).to_csv(salida, index=False)
print(f"base={base.round()}  escala={escala.round()}  ->  {salida}")
