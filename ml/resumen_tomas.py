#!/usr/bin/env python3
"""Revisa las tomas de ml/data/raw y avisa de problemas.

Uso:  python3 ml/resumen_tomas.py            (todas las tomas)
      python3 ml/resumen_tomas.py biceps     (solo las de esa accion)

Por toma:  duracion, media y percentil 95 de emg1/emg2, % de saturacion y huecos.
Por accion: media de esos valores; sirve para ver si las clases se separan
y para elegir umbrales del clasificador de respaldo.
"""
import sys
from pathlib import Path

import numpy as np
import pandas as pd

RAW = Path(__file__).resolve().parent / "data" / "raw"
FS_HZ = 200
PERIODO_MS = 1000 // FS_HZ
SAT = 4090


def analizar(ruta):
    sujeto, accion, _ = ruta.stem.split("_", 2)
    df = pd.read_csv(ruta)
    dt = np.diff(df["timestamp"].to_numpy())
    huecos = int(np.sum(np.round(dt[dt > 1.5 * PERIODO_MS] / PERIODO_MS) - 1))
    e1, e2 = df["emg1"].to_numpy(), df["emg2"].to_numpy()
    return {
        "archivo": ruta.name, "sujeto": sujeto, "accion": accion,
        "seg": len(df) / FS_HZ,
        "e1_media": e1.mean(), "e1_p95": np.percentile(e1, 95),
        "e2_media": e2.mean(), "e2_p95": np.percentile(e2, 95),
        "sat_%": 100 * np.mean((e1 >= SAT) | (e2 >= SAT)),
        "huecos": huecos,
    }


def main():
    filtro = sys.argv[1] if len(sys.argv) > 1 else None
    filas = []
    for ruta in sorted(RAW.glob("*.csv")):
        try:
            f = analizar(ruta)
        except (ValueError, KeyError, pd.errors.EmptyDataError):
            print(f"[?] No se pudo leer {ruta.name}")
            continue
        if filtro is None or f["accion"] == filtro:
            filas.append(f)
    if not filas:
        print(f"No hay tomas en {RAW}")
        return
    t = pd.DataFrame(filas)
    pd.set_option("display.width", 200)
    print(t.drop(columns="sujeto").round(1).to_string(index=False))

    print("\n=== Resumen por accion (promedio de las tomas) ===")
    res = t.groupby("accion").agg(tomas=("archivo", "count"), seg=("seg", "sum"),
                                  e1_media=("e1_media", "mean"), e2_media=("e2_media", "mean"),
                                  e1_p95=("e1_p95", "mean"), e2_p95=("e2_p95", "mean"))
    print(res.round(1).to_string())

    print("\n=== Avisos ===")
    avisos = 0
    for _, f in t.iterrows():
        if f["sat_%"] > 0:
            print(f"- {f['archivo']}: {f['sat_%']:.1f}% saturado (baja la ganancia)"); avisos += 1
        if f["huecos"] > 0:
            print(f"- {f['archivo']}: {int(f['huecos'])} muestras perdidas"); avisos += 1
    rep = t[t["accion"] == "reposo"]
    if len(rep) and (rep["e1_p95"].max() > 0.15 * 4095 or rep["e2_p95"].max() > 0.15 * 4095):
        print("- En reposo hay nivel alto (>15% del rango): revisa electrodos/ganancia."); avisos += 1
    if not avisos:
        print("Sin problemas detectados.")


if __name__ == "__main__":
    main()
