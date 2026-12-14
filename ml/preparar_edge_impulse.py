#!/usr/bin/env python3
"""Prepara las tomas de ml/data/raw para Edge Impulse.

Cada toma tiene UNA etiqueta (la accion del nombre), pero dentro hay tramos sin
contraccion (valles entre rafagas, inicios, finales). Este script corta cada toma
en tramos y reasigna la etiqueta segun lo que hace el musculo:

  reposo  -> toma completa (recortando bordes). Los "valles" de las tomas activas NO
             se guardan como reposo (el musculo aun no se relajo del todo y son
             ambiguos: en las pruebas fallaban ~50 %); usa --incluir-valles para
             guardarlos
  biceps  -> tramos donde emg1 supera su umbral; los valles pasan a reposo
  triceps -> tramos donde emg2 supera su umbral; los valles pasan a reposo
  ambos   -> tramos donde LOS DOS canales superan su umbral; los valles pasan a
             reposo; los tramos donde solo sube un canal se descartan (ambiguos)

El umbral de cada canal es por sujeto: percentil 95 de la media de ventanas de
250 ms en sus tomas de reposo quieto (posturas 90, caido, exten).

Uso (desde la raiz del repo):
(tambien: --incluir-valles)
    python ml/preparar_edge_impulse.py --test S05
    python ml/preparar_edge_impulse.py --test ""        # sin sujeto de prueba (modelo final)

Salida: ml/data/clean/{train,test}/<etiqueta>.<toma>.<k>.csv  y  ml/data/clean/subir.sh
"""
import argparse
import io
import shutil
from pathlib import Path

import numpy as np
import pandas as pd

FS = 200
MS = FS / 1000.0                      # muestras por ms
ACCIONES = ["reposo", "biceps", "triceps", "ambos"]
POSTURAS = {"90", "caido", "exten", "extendido"}
SUAVIZADO_MS = 250                    # media movil para detectar actividad
MIN_MS = 500                          # tramo minimo (= ventana del modelo)
PAD_MS = 100                          # margen que se agrega a cada tramo activo
TRIM_MS = 150                         # recorte de bordes en tramos de reposo
GAP_MS = {"ambos": 200, "biceps": 300, "triceps": 300}   # huecos que se rellenan

RAW = Path(__file__).resolve().parent / "data" / "raw"
OUT = Path(__file__).resolve().parent / "data" / "clean"


def leer(ruta):
    # tolera \r sueltos (archivos tocados con awk/sed)
    with open(ruta, newline="") as f:
        txt = f.read().replace("\r", "")
    return pd.read_csv(io.StringIO(txt))[["emg1", "emg2"]].to_numpy(dtype=float)


def media_movil(x, ms):
    k = max(1, int(ms * MS))
    ker = np.ones(k) / k
    return np.column_stack([np.convolve(x[:, i], ker, mode="same") for i in range(x.shape[1])])


def tramos(mask):
    """Lista de (inicio, fin) de los True consecutivos (fin exclusivo)."""
    d = np.diff(np.r_[0, mask.astype(int), 0])
    return list(zip(np.where(d == 1)[0], np.where(d == -1)[0]))


def rellenar_huecos(mask, gap_ms):
    gap = int(gap_ms * MS)
    out = mask.copy()
    for a, b in tramos(~mask):
        if a > 0 and b < len(mask) and (b - a) <= gap:
            out[a:b] = True
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--test", default="S05", help="sujeto reservado para prueba ('' = ninguno)")
    ap.add_argument("--incluir-valles", action="store_true",
                    help="guardar como reposo los valles de las tomas activas (no recomendado)")
    args = ap.parse_args()

    tomas = []
    for ruta in sorted(RAW.glob("*.csv")):
        tag, accion, marca = ruta.stem.split("_", 2)
        if accion not in ACCIONES:
            print(f"[?] accion desconocida, se ignora: {ruta.name}")
            continue
        tomas.append(dict(ruta=ruta, tag=tag, sujeto=tag.split("-")[0], accion=accion,
                          marca=marca, x=leer(ruta)))

    # Umbrales por sujeto
    umbral = {}
    for s in sorted({t["sujeto"] for t in tomas}):
        quieto = [media_movil(t["x"], SUAVIZADO_MS) for t in tomas
                  if t["sujeto"] == s and t["accion"] == "reposo"
                  and t["tag"].split("-")[-1] in POSTURAS]
        if not quieto:
            print(f"[!] {s}: sin reposo quieto; umbral = 2x mediana de todo su reposo")
            quieto = [media_movil(t["x"], SUAVIZADO_MS) for t in tomas
                      if t["sujeto"] == s and t["accion"] == "reposo"]
            umbral[s] = 2 * np.median(np.vstack(quieto), axis=0)
        else:
            umbral[s] = np.percentile(np.vstack(quieto), 95, axis=0)
        print(f"{s}: umbral emg1={umbral[s][0]:.0f} emg2={umbral[s][1]:.0f}")

    if OUT.exists():
        shutil.rmtree(OUT)
    for d in ("train", "test"):
        (OUT / d).mkdir(parents=True)

    cuenta = {}
    min_n, pad, trim = int(MIN_MS * MS), int(PAD_MS * MS), int(TRIM_MS * MS)

    def guardar(t, etiqueta, a, b, k):
        seg = t["x"][a:b]
        if len(seg) < min_n:
            return
        carpeta = "test" if t["sujeto"] == args.test else "train"
        nombre = f"{etiqueta}.{t['tag']}.{t['marca']}.k{k:02d}.csv"
        df = pd.DataFrame({"timestamp": (np.arange(len(seg)) * 1000 // FS).astype(int),
                           "emg1": seg[:, 0].round().astype(int),
                           "emg2": seg[:, 1].round().astype(int)})
        df.to_csv(OUT / carpeta / nombre, index=False)
        c = cuenta.setdefault((carpeta, etiqueta), [0, 0.0])
        c[0] += 1
        c[1] += len(seg) / FS

    for t in tomas:
        n = len(t["x"])
        if t["accion"] == "reposo":
            guardar(t, "reposo", int(250 * MS), n - int(250 * MS), 0)
            continue
        ma = media_movil(t["x"], SUAVIZADO_MS)
        u = umbral[t["sujeto"]]
        c1, c2 = ma[:, 0] > u[0], ma[:, 1] > u[1]
        if t["accion"] == "biceps":
            activo, limpio = c1, c1
        elif t["accion"] == "triceps":
            activo, limpio = c2, c2
        else:                                   # ambos
            activo, limpio = c1 | c2, c1 & c2
        activo = rellenar_huecos(activo, GAP_MS[t["accion"]])
        limpio = rellenar_huecos(limpio, GAP_MS[t["accion"]]) & activo
        k = 0
        # tramos activos
        for a, b in tramos(activo):
            a2, b2 = max(0, a - pad), min(n, b + pad)
            if t["accion"] == "ambos":
                # solo se acepta si en el nucleo del tramo estan los dos canales
                if limpio[a:b].mean() < 0.6:
                    continue                    # ambiguo: solo subio un canal
            guardar(t, t["accion"], a2, b2, k); k += 1
        # valles -> reposo (solo si se pide)
        if args.incluir_valles:
            for a, b in tramos(~activo):
                guardar(t, "reposo", a + trim, b - trim, k); k += 1

    print("\nTramos generados (nº y segundos):")
    filas = []
    for d in ("train", "test"):
        for e in ACCIONES:
            c = cuenta.get((d, e), [0, 0.0])
            filas.append((d, e, c[0], round(c[1], 1)))
    print(pd.DataFrame(filas, columns=["conjunto", "etiqueta", "tramos", "segundos"]).to_string(index=False))

    with open(OUT / "subir.sh", "w") as f:
        f.write("#!/bin/bash\n# Requiere: npm install -g edge-impulse-cli\n"
                "# Con cuenta de Google (sin contrasena) usa la API key del proyecto:\n"
                "#   export EI_API_KEY=ei_xxxxx   (Studio > Dashboard > Keys). No la subas a git.\n")
        f.write(f"cd \"{OUT}\"\n")
        for d, cat in (("train", "training"), ("test", "testing")):
            for e in ACCIONES:
                if cuenta.get((d, e)):
                    f.write(f"edge-impulse-uploader ${{EI_API_KEY:+--api-key \"$EI_API_KEY\"}} "
                            f"--category {cat} --label {e} {d}/{e}.*.csv\n")
    print(f"\nListo. Sujeto de prueba: {args.test or '(ninguno)'}.  Ejecuta: bash {OUT}/subir.sh")


if __name__ == "__main__":
    main()
