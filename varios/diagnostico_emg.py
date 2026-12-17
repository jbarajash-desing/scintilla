"""
Diagnóstico EMG: ¿lo que entra al modelo en vivo se parece al entrenamiento?

1) En tu monitor, justo ANTES de llamar al clasificador:

       from diagnostico_emg import registrar
       registrar(features, canales=2)   # la MISMA lista/array que recibe el modelo

   Ejecuta el monitor, quédate en REPOSO unos 20 s y ciérralo.

2) Exporta el dataset de Edge Impulse, descomprímelo y ejecuta:

       python3 diagnostico_emg.py carpeta_del_dataset
"""
import csv, json, sys, time
from pathlib import Path
import numpy as np

SALIDA = Path("ventanas_vivo")
_n = 0

def registrar(features, canales, max_ventanas=200):
    """Guarda la ventana tal como la ve el modelo, con la hora de captura."""
    global _n
    if _n >= max_ventanas:
        return
    SALIDA.mkdir(exist_ok=True)
    x = np.asarray(features, dtype=float).reshape(-1, canales)  # intercalado c1,c2,c1,c2
    np.savez(SALIDA / f"v{_n:04d}.npz", x=x, t=time.time())
    _n += 1

def estadisticas(x, fs):
    filas = []
    for c in range(x.shape[1]):
        s = x[:, c]
        ac = s - s.mean()
        esp = np.abs(np.fft.rfft(ac)) ** 2
        f = np.fft.rfftfreq(len(s), 1 / fs)
        total = esp.sum() or 1
        filas.append([s.mean(), ac.std(), s.min(), s.max(),
                      100 * esp[(f > 58) & (f < 62)].sum() / total])
    return np.array(filas)

def leer(ruta):
    """Devuelve (datos [muestras, canales], fs) de un JSON o CSV de Edge Impulse."""
    if ruta.suffix == ".json":
        p = json.loads(ruta.read_text()).get("payload")
        if not p:
            return None
        x = np.array(p["values"], dtype=float)
        return x.reshape(len(x), -1), 1000 / p["interval_ms"]
    filas = list(csv.reader(ruta.open()))
    m = np.array(filas[1:], dtype=float)
    return m[:, 1:], 1000 / np.median(np.diff(m[:, 0]))  # 1a columna: tiempo en ms

def imprimir(nombre, lista):
    m = np.median(np.stack(lista), axis=0)
    for c, (media, std, mn, mx, red) in enumerate(m):
        print(f"{nombre:<18} canal {c+1}: media={media:10.3f} std={std:10.3f} "
              f"min={mn:10.3f} max={mx:10.3f} 60Hz={red:5.1f}%")

def main(carpeta):
    grupos, frecuencias = {}, []
    for ruta in Path(carpeta).rglob("*"):
        if ruta.suffix not in (".json", ".csv"):
            continue
        try:
            dato = leer(ruta)
        except (ValueError, KeyError, IndexError):
            print("No pude leer:", ruta.name)
            continue
        if dato:
            x, fs = dato
            etiqueta = ruta.name.split(".")[0]
            grupos.setdefault(etiqueta, []).append(estadisticas(x, fs))
            frecuencias.append(fs)
    if not grupos:
        sys.exit("No encontré datos de entrenamiento en esa carpeta.")
    fs = float(np.median(frecuencias))
    print(f"\nFrecuencia de entrenamiento: {fs:.1f} Hz\n--- ENTRENAMIENTO ---")
    for etiqueta, lista in sorted(grupos.items()):
        imprimir(f"{etiqueta} ({len(lista)})", lista)

    vivo = [np.load(p) for p in sorted(SALIDA.glob("*.npz"))]
    if not vivo:
        sys.exit("\nNo hay ventanas en vivo. Haz primero el paso 1.")
    print("\n--- EN VIVO ---")
    imprimir("vivo", [estadisticas(v["x"], fs) for v in vivo])
    print(f"\nMuestras por ventana en vivo: {len(vivo[0]['x'])}")
    if len(vivo) > 1:
        paso = np.median(np.diff([float(v["t"]) for v in vivo]))
        print(f"Tiempo entre inferencias: {paso*1000:.0f} ms")

if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
