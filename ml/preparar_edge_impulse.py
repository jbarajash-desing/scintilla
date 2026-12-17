#!/usr/bin/env python3
"""Prepara las tomas de ml/data/raw para Edge Impulse con normalizacion por sujeto/sesion.

Cada toma tiene UNA etiqueta (la accion del nombre), pero dentro hay tramos sin
contraccion. Este script corta cada toma en tramos, normaliza la amplitud y
reasigna la etiqueta segun lo que hace el musculo:

  reposo  -> toma completa (recortando bordes).
  biceps  -> tramos donde emg1 supera su umbral
  triceps -> tramos donde emg2 supera su umbral
  ambos   -> tramos donde LOS DOS canales superan su umbral (simultaneidad >= 0.8)

Normalizacion (x100, enteros), segun --norm:
  reposo (defecto): x_norm = 100*max(0, x-base) / max(p95_reposo - base, 10)
                    100 = limite superior del reposo. La contraccion puede subir a miles.
  mvc:              x_norm = 100*max(0, x-base) / max(p95_contraccion - base, 10)
                    100 = contraccion maxima del canal en esa sesion (emg1 con sus tomas
                    de biceps, emg2 con las de triceps). Reposo queda en ~0-30.
                    En el firmware exige calibrar: reposo + biceps maximo + triceps maximo.

Uso:
    python3 ml/preparar_edge_impulse.py --test S05T
    python3 ml/preparar_edge_impulse.py --test S05T --norm mvc
    python3 ml/preparar_edge_impulse.py --solo-sujeto S05 --test S05T --norm mvc
    python3 ml/preparar_edge_impulse.py --test S05T --norm mvc --excluir ambos   # 3 clases
    python3 ml/preparar_edge_impulse.py --test ""
En Edge Impulse (bloque Flatten): Scale axes = 0.01.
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
SIMULTANEIDAD_AMBOS = 0.80            # fraccion minima del tramo con ambos canales activos
CANALES_INVERTIDOS = ("S05B-", "S05T-")   # sesiones con cables cruzados

RAW = Path(__file__).resolve().parent / "data" / "raw"
OUT = Path(__file__).resolve().parent / "data" / "clean"


def leer(ruta):
    # tolera \r sueltos (archivos tocados con awk/sed)
    with open(ruta, newline="") as f:
        txt = f.read().replace("\r", "")
    df = pd.read_csv(io.StringIO(txt))
    if ruta.name.startswith(CANALES_INVERTIDOS):
        return df[["emg2", "emg1"]].to_numpy(dtype=float)
    return df[["emg1", "emg2"]].to_numpy(dtype=float)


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
    ap.add_argument("--test", default="S05T", help="sujeto/sesion reservado para prueba ('' = ninguno)")
    ap.add_argument("--mitad", default="", help="sujeto cuyas tomas alternas van a prueba")
    ap.add_argument("--solo-sujeto", default="", help="prefijo para filtrar (ej. 'S05' incluye S05, S05B, S05T)")
    ap.add_argument("--incluir-valles", action="store_true",
                    help="guardar como reposo los valles de las tomas activas (no recomendado)")
    ap.add_argument("--excluir", nargs="*", default=[],
                    help="acciones que no se procesan ni se suben (ej. --excluir ambos para un modelo de 3 clases)")
    ap.add_argument("--norm", choices=["reposo", "mvc"], default="reposo",
                    help="escala de normalizacion (ver cabecera)")
    ap.add_argument("--umbral-k", type=float, default=1.0,
                    help="multiplica (p95_reposo - base) para detectar actividad; 1 = como antes, "
                         "2 = etiquetas mas estrictas (menos ventanas de reposo etiquetadas como accion)")
    args = ap.parse_args()

    tomas = []
    for ruta in sorted(RAW.glob("*.csv")):
        tag, accion, marca = ruta.stem.split("_", 2)
        if accion not in ACCIONES:
            print(f"[?] accion desconocida, se ignora: {ruta.name}")
            continue
        if accion in args.excluir:
            continue
        sujeto = tag.split("-")[0]
        if args.solo_sujeto and not sujeto.startswith(args.solo_sujeto):
            continue
        tomas.append(dict(ruta=ruta, tag=tag, sujeto=sujeto, accion=accion,
                          marca=marca, x=leer(ruta)))

    # Calibracion por sujeto/sesion
    base, umbral, u_det, escala = {}, {}, {}, {}
    for s in sorted({t["sujeto"] for t in tomas}):
        quieto_raw = [t["x"] for t in tomas
                      if t["sujeto"] == s and t["accion"] == "reposo"
                      and t["tag"].split("-")[-1].lower() in POSTURAS]
        if not quieto_raw:
            print(f"[!] {s}: sin reposo quieto; usando todo su reposo para calibrar")
            quieto_raw = [t["x"] for t in tomas if t["sujeto"] == s and t["accion"] == "reposo"]
        quieto_ma = [media_movil(x, SUAVIZADO_MS) for x in quieto_raw]
        base[s] = np.median(np.vstack(quieto_raw), axis=0)
        umbral[s] = np.percentile(np.vstack(quieto_ma), 95, axis=0)
        u_det[s] = base[s] + args.umbral_k * (umbral[s] - base[s])
        esc_rep = np.maximum(umbral[s] - base[s], 10.0)
        if args.norm == "mvc":
            mvc = np.full(2, np.nan)
            for canal, accion in ((0, "biceps"), (1, "triceps")):
                ma = [media_movil(t["x"], SUAVIZADO_MS)[:, canal] for t in tomas
                      if t["sujeto"] == s and t["accion"] == accion]
                if ma:
                    mvc[canal] = np.percentile(np.concatenate(ma), 95)
            if np.isnan(mvc).any():
                print(f"[!] {s}: sin tomas de biceps/triceps para MVC; ese canal usa escala de reposo")
            escala[s] = np.where(np.isnan(mvc), esc_rep, np.maximum(mvc - base[s], 10.0))
        else:
            escala[s] = esc_rep
        print(f"{s:5s} | base=({base[s][0]:6.1f}, {base[s][1]:6.1f}) "
              f"| p95reposo=({umbral[s][0]:6.1f}, {umbral[s][1]:6.1f}) "
              f"| escala[{args.norm}]=({escala[s][0]:6.1f}, {escala[s][1]:6.1f})")

    # --mitad: dentro de cada accion, las tomas alternas (ordenadas por fecha) van a prueba
    mitad_test = set()
    if args.mitad:
        for accion in ACCIONES:
            grupo = sorted((t for t in tomas if t["sujeto"] == args.mitad and t["accion"] == accion),
                           key=lambda t: t["marca"])
            mitad_test |= {t["ruta"].name for j, t in enumerate(grupo) if j % 2 == 1}

    if OUT.exists():
        shutil.rmtree(OUT)
    for d in ("train", "test"):
        (OUT / d).mkdir(parents=True)

    cuenta, filas_det, por_toma, descartes = {}, [], {}, []
    min_n, pad, trim = int(MIN_MS * MS), int(PAD_MS * MS), int(TRIM_MS * MS)

    def normalizar(seg, sujeto):
        return 100.0 * np.maximum(0.0, seg - base[sujeto]) / escala[sujeto]

    def guardar(t, etiqueta, a, b, k):
        seg = t["x"][a:b]
        if len(seg) < min_n:
            return
        seg_norm = normalizar(seg, t["sujeto"])
        es_test = (args.test and t["sujeto"] == args.test) or t["ruta"].name in mitad_test
        carpeta = "test" if es_test else "train"
        nombre = f"{etiqueta}.{t['tag']}.{t['marca']}.k{k:02d}.csv"
        df = pd.DataFrame({"timestamp": (np.arange(len(seg_norm)) * 1000 // FS).astype(int),
                           "emg1": seg_norm[:, 0].round().astype(int),
                           "emg2": seg_norm[:, 1].round().astype(int)})
        df.to_csv(OUT / carpeta / nombre, index=False)
        c = cuenta.setdefault((carpeta, etiqueta), [0, 0.0])
        c[0] += 1
        c[1] += len(seg_norm) / FS
        por_toma[t["ruta"].name] = por_toma.get(t["ruta"].name, 0) + 1
        filas_det.append(dict(conjunto=carpeta, sujeto=t["sujeto"], etiqueta=etiqueta,
                              seg=len(seg_norm) / FS, m1=seg_norm[:, 0].mean(), m2=seg_norm[:, 1].mean()))

    for t in tomas:
        n = len(t["x"])
        if t["accion"] == "reposo":
            guardar(t, "reposo", int(250 * MS), n - int(250 * MS), 0)
            continue
        ma = media_movil(t["x"], SUAVIZADO_MS)
        u = u_det[t["sujeto"]]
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
        for a, b in tramos(activo):
            a2, b2 = max(0, a - pad), min(n, b + pad)
            if t["accion"] == "ambos":
                simult = limpio[a:b].mean()
                if simult < SIMULTANEIDAD_AMBOS:
                    descartes.append((t, a, b, simult))
                    continue                    # ambiguo: solo subio un canal
            guardar(t, t["accion"], a2, b2, k); k += 1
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

    # --- Diagnostico ---------------------------------------------------------
    print("\nDIAGNOSTICO 1: amplitud normalizada media por sujeto y etiqueta")
    print("(si triceps y ambos tienen emg1/emg2 parecido, la amplitud sola no los separa)")
    det = pd.DataFrame(filas_det)
    if len(det):
        res = det.groupby(["conjunto", "sujeto", "etiqueta"]).agg(
            tramos=("seg", "count"), segundos=("seg", "sum"),
            emg1=("m1", "median"), emg2=("m2", "median")).round(1)
        res["emg1/emg2"] = (res["emg1"] / (res["emg2"] + 1e-6)).round(2)
        print(res.to_string())

    print("\nDIAGNOSTICO 2: tomas activas que no produjeron ningun tramo")
    sin = [t["ruta"].name for t in tomas if t["accion"] != "reposo" and por_toma.get(t["ruta"].name, 0) == 0]
    print("\n".join(f"  [!] {x}" for x in sin) if sin else "  ninguna")

    print("\nDIAGNOSTICO 3: tramos de 'ambos' descartados por simultaneidad < "
          f"{SIMULTANEIDAD_AMBOS} (por sujeto)")
    if descartes:
        resumen = pd.Series([d[0]["sujeto"] for d in descartes]).value_counts()
        print(resumen.to_string())
        if args.test:
            for t, a, b, sim in descartes:
                if t["sujeto"] == args.test:
                    print(f"  {t['ruta'].name}: {a/FS:.1f}-{b/FS:.1f}s simultaneidad={sim:.2f}")
    else:
        print("  ninguno")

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
    print(f"\nListo (norm={args.norm}, umbral-k={args.umbral_k}). Prueba: "
          f"{('sujeto ' + args.test) if args.test else ''}{(' mitad de ' + args.mitad) if args.mitad else ''}"
          f"{'(ninguna)' if not (args.test or args.mitad) else ''}.")
    print(f"Edge Impulse: Flatten > Scale axes = 0.01.  Ejecuta: bash {OUT}/subir.sh")


if __name__ == "__main__":
    main()
