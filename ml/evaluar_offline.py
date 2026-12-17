#!/usr/bin/env python3
"""Evalua offline (sin Edge Impulse) los tramos de ml/data/clean.

Replica el procesado del impulse: ventanas de 500 ms cada 100 ms y las 10 features del
bloque Flatten (media, min, max, RMS y desviacion por canal). Sirve para comparar rapido
combinaciones de datos antes de subirlas. Los numeros no seran identicos a Edge Impulse,
pero las diferencias entre experimentos si son comparables.

Requiere: pip install scikit-learn

Uso (despues de correr preparar_edge_impulse.py):
    python3 ml/evaluar_offline.py
    python3 ml/evaluar_offline.py --equilibrar
    python3 ml/evaluar_offline.py --entrenar-con S05 S05B      # solo esos sujetos entrenan
    python3 ml/evaluar_offline.py --excluir ambos               # prueba de 3 clases
"""
import argparse
from pathlib import Path

import numpy as np
import pandas as pd
from sklearn.ensemble import RandomForestClassifier
from sklearn.metrics import confusion_matrix
from sklearn.model_selection import GroupKFold
from sklearn.neural_network import MLPClassifier
from sklearn.pipeline import make_pipeline
from sklearn.preprocessing import StandardScaler

CLEAN = Path(__file__).resolve().parent / "data" / "clean"
ETIQUETAS = ["reposo", "biceps", "triceps", "ambos"]
VENTANA, PASO = 100, 20               # 500 ms y 100 ms a 200 Hz


def features(seg):
    f = []
    for i in range(2):
        x = seg[:, i]
        f += [x.mean(), x.min(), x.max(), np.sqrt((x ** 2).mean()), x.std()]
    return f


def cargar(split, prefijos=None, excluir=()):
    X, y, grupo, sujeto = [], [], [], []
    for r in sorted((CLEAN / split).glob("*.csv")):
        p = r.name.split(".")
        etiqueta, tag, marca = p[0], p[1], p[2]
        if etiqueta in excluir:
            continue
        suj = tag.split("-")[0]
        if prefijos and not suj.startswith(tuple(prefijos)):
            continue
        d = pd.read_csv(r)[["emg1", "emg2"]].to_numpy(float)
        for a in range(0, len(d) - VENTANA + 1, PASO):
            X.append(features(d[a:a + VENTANA]))
            y.append(etiqueta)
            grupo.append(f"{tag}.{marca}")
            sujeto.append(suj)
    return np.array(X), np.array(y), np.array(grupo), np.array(sujeto)


def equilibrar(X, y, rng):
    clases, cuentas = np.unique(y, return_counts=True)
    n = cuentas.max()
    idx = np.concatenate([rng.choice(np.where(y == c)[0], n, replace=True) for c in clases])
    return X[idx], y[idx]


MODELOS = {
    "MLP 20-10 (parecido a Edge Impulse)": lambda: make_pipeline(
        StandardScaler(), MLPClassifier((20, 10), max_iter=500, random_state=0)),
    "RandomForest (referencia de separabilidad)": lambda: RandomForestClassifier(
        n_estimators=200, class_weight="balanced", random_state=0, n_jobs=-1),
}


def ajustar_predecir(fabrica, Xtr, ytr, Xte, bal):
    if bal:
        Xtr, ytr = equilibrar(Xtr, ytr, np.random.default_rng(0))
    m = fabrica()
    m.fit(Xtr, ytr)
    return m.predict(Xte)


def mostrar(y_true, y_pred, etiquetas):
    cm = confusion_matrix(y_true, y_pred, labels=etiquetas)
    pct = 100 * cm / np.maximum(cm.sum(1, keepdims=True), 1)
    df = pd.DataFrame(pct.round(1), columns=etiquetas,
                      index=[f"{e} (n={n})" for e, n in zip(etiquetas, cm.sum(1))])
    print(df.to_string())
    print(f"  precision global: {100 * np.mean(y_true == y_pred):.1f} %   "
          f"media por clase: {np.mean(np.diag(pct)):.1f} %")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--entrenar-con", nargs="*", default=None, help="prefijos de sujeto que entrenan")
    ap.add_argument("--excluir", nargs="*", default=[], help="etiquetas a omitir (ej. ambos)")
    ap.add_argument("--equilibrar", action="store_true", help="replica ventanas de clases minoritarias al entrenar")
    args = ap.parse_args()

    etiquetas = [e for e in ETIQUETAS if e not in args.excluir]
    Xtr, ytr, gtr, _ = cargar("train", args.entrenar_con, args.excluir)
    Xte, yte, _, _ = cargar("test", None, args.excluir)
    if len(Xtr) == 0:
        raise SystemExit("No hay datos de entrenamiento en ml/data/clean/train")
    print("Ventanas de entrenamiento:", dict(zip(*np.unique(ytr, return_counts=True))))
    print("Ventanas de prueba:       ", dict(zip(*np.unique(yte, return_counts=True))))

    for nombre, fabrica in MODELOS.items():
        print(f"\n===== {nombre} =====")
        n_folds = min(5, len(np.unique(gtr)))
        if n_folds >= 2:
            pred = np.empty(len(ytr), dtype=object)
            for tr, va in GroupKFold(n_folds).split(Xtr, ytr, gtr):
                pred[va] = ajustar_predecir(fabrica, Xtr[tr], ytr[tr], Xtr[va], args.equilibrar)
            print("\nValidacion cruzada POR TOMA (sin fuga entre ventanas solapadas), filas = real:")
            mostrar(ytr, pred.astype(str), etiquetas)
        if len(Xte):
            pred = ajustar_predecir(fabrica, Xtr, ytr, Xte, args.equilibrar)
            print("\nPRUEBA (sesion reservada), filas = real:")
            mostrar(yte, pred, etiquetas)
        else:
            print("\n(no hay datos de prueba)")


if __name__ == "__main__":
    main()
