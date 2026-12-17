#!/usr/bin/env python3
"""Audita ml/data/raw y ml/data/clean para detectar anomalias entre sesiones/sujetos."""
import io
from pathlib import Path
import numpy as np
import pandas as pd

BASE = Path(__file__).resolve().parent / "data"
RAW = BASE / "raw"
CLEAN = BASE / "clean"


def leer_csv(ruta):
    with open(ruta, newline="") as f:
        txt = f.read().replace("\r", "")
    return pd.read_csv(io.StringIO(txt))


def main():
    print("=== 1. AUDITORIA DE RAW (por sujeto/sesion y accion) ===")
    filas_raw = []
    for r in sorted(RAW.glob("*.csv")):
        partes = r.stem.split("_")
        if len(partes) < 3:
            print(f"[ERROR NOMBRE] Formato invalido: {r.name}")
            continue
        tag, accion = partes[0], partes[1]
        sujeto = tag.split("-")[0]
        df = leer_csv(r)
        if not {"emg1", "emg2"}.issubset(df.columns):
            print(f"[ERROR COLUMNAS] {r.name}: {list(df.columns)}")
            continue
        e1, e2 = df["emg1"].to_numpy(float), df["emg2"].to_numpy(float)
        filas_raw.append({
            "sujeto": sujeto,
            "accion": accion,
            "archivo": r.name,
            "dur_s": round(len(df) / 200.0, 1),
            "emg1_med": np.median(e1),
            "emg1_p90": np.percentile(e1, 90),
            "emg2_med": np.median(e2),
            "emg2_p90": np.percentile(e2, 90),
            "ratio_1_2": round(np.percentile(e1, 90) / (np.percentile(e2, 90) + 1e-6), 2),
        })

    df_raw = pd.DataFrame(filas_raw)
    resumen = df_raw.groupby(["sujeto", "accion"]).agg(
        tomas=("archivo", "count"),
        seg_tot=("dur_s", "sum"),
        e1_med=("emg1_med", "mean"),
        e1_p90=("emg1_p90", "mean"),
        e2_med=("emg2_med", "mean"),
        e2_p90=("emg2_p90", "mean"),
        ratio_e1_e2=("ratio_1_2", "mean"),
    ).round(1)
    print(resumen.to_string())

    print("\n=== 2. ALERTAS DE CROSSTALK O CANALES INVERTIDOS EN RAW ===")
    for _, row in df_raw.iterrows():
        # En biceps deberia dominar emg1 (ratio > 1.2); en triceps deberia dominar emg2 (ratio < 0.85)
        if row["accion"] == "biceps" and row["ratio_1_2"] < 1.0:
            print(f"[SOSPECHOSO BICEPS] {row['archivo']} -> emg1_p90={row['emg1_p90']:.0f}, emg2_p90={row['emg2_p90']:.0f} (ratio={row['ratio_1_2']})")
        elif row["accion"] == "triceps" and row["ratio_1_2"] > 1.0:
            print(f"[SOSPECHOSO TRICEPS] {row['archivo']} -> emg1_p90={row['emg1_p90']:.0f}, emg2_p90={row['emg2_p90']:.0f} (ratio={row['ratio_1_2']})")

    print("\n=== 3. AUDITORIA DE CLEAN (lo que realmente sube subir.sh) ===")
    if not CLEAN.exists():
        print("No existe ml/data/clean.")
        return

    filas_clean = []
    for split in ("train", "test"):
        for r in sorted((CLEAN / split).glob("*.csv")):
            etiqueta = r.name.split(".")[0]
            sujeto = r.name.split(".")[1].split("-")[0]
            df = leer_csv(r)
            e1, e2 = df["emg1"].to_numpy(float), df["emg2"].to_numpy(float)
            filas_clean.append({
                "split": split,
                "etiqueta": etiqueta,
                "sujeto": sujeto,
                "dur_s": len(df) / 200.0,
                "e1_mean": e1.mean(),
                "e2_mean": e2.mean(),
                "e1_max": e1.max(),
                "e2_max": e2.max(),
            })

    df_clean = pd.DataFrame(filas_clean)
    print(df_clean.groupby(["split", "etiqueta"]).agg(
        archivos=("dur_s", "count"),
        seg_tot=("dur_s", "sum"),
        e1_mean=("e1_mean", "mean"),
        e2_mean=("e2_mean", "mean"),
        e1_max=("e1_max", "mean"),
        e2_max=("e2_max", "mean"),
    ).round(1).to_string())


if __name__ == "__main__":
    main()
