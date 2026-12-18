#!/usr/bin/env python3
"""
replay_pc.py - Reproduce grabaciones de EMG hacia la placa como si las leyera el sensor.

El CSV se queda en el PC. La placa (firmware con REPLAY_MODE 1) recibe una linea por muestra
a 200 Hz y hace TODO lo demas igual que en vivo: calibracion, ventana de 500 ms, modelo,
compuerta, intent y motores. Aqui se guarda la telemetria que imprime la placa.

Flujo:
  1. Espera las pistas de calibracion del firmware ("... y pulsa el boton") y por cada una manda
     el "boton" virtual + 6 s de grabacion (reposo, biceps MVC, triceps MVC).
  2. Comprueba que el "# Calibrado. base=... escala=..." de la placa coincide con el calculo del PC.
  3. Transmite las grabaciones de prueba a 200 Hz (+ cambios de articulacion opcionales).
  4. Guarda la telemetria en el mismo formato CSV que imprime el firmware y muestra un resumen.

Requiere: pip install pyserial
"""
import argparse
import bisect
import csv
import os
import queue
import re
import struct
import sys
import threading
import time
from datetime import datetime

FS = 200                    # Hz, igual que el firmware
PERIODO = 1.0 / FS
N_SETTLE = 200              # 1 s que el firmware descarta al empezar cada fase de calibracion
N_CAL = 1000                # 5 s que usa para calibrar
N_FASE = N_SETTLE + N_CAL
N_MEDIA = 50
ESCALA_MIN = 800.0          # calibracion.h

FASES = ["REPOSO", "BICEPS", "TRICEPS"]
RE_TELEM = re.compile(r"^\d+,-?[\d.]+,-?[\d.]+,-?[\d.]+,(REST|BICEPS|TRICEPS),(NONE|MOVE_POS|MOVE_NEG),\w+,\d+$")
RE_CAL = re.compile(r"# Calibrado\. base=\(([-\d.]+), ([-\d.]+)\) escala=\(([-\d.]+), ([-\d.]+)\)")


# ----------------------------------------------------------------------------
# Lectura de CSV
# ----------------------------------------------------------------------------
class ErrorDatos(Exception):
    pass


def _partir_ruta(txt):
    """'archivo.csv@2.5-8' -> (archivo.csv, 2.5, 8.0). Sin @: (archivo, None, None)."""
    if "@" in txt:
        ruta, _, rango = txt.rpartition("@")
        m = re.match(r"^(\d+(?:\.\d+)?)-(\d+(?:\.\d+)?)$", rango)
        if m:
            return ruta, float(m.group(1)), float(m.group(2))
    return txt, None, None


def _num(s):
    try:
        return float(s)
    except ValueError:
        return None


def _elegir_col(nombres, patron, explicito):
    if explicito is not None:
        if explicito.isdigit():
            return int(explicito)
        for i, n in enumerate(nombres):
            if n == explicito.strip().lower():
                return i
        raise ErrorDatos(f"No existe la columna '{explicito}'. Columnas: {nombres}")
    for i, n in enumerate(nombres):
        if re.search(patron, n):
            return i
    return None


def cargar_csv(texto, col_t=None, col_1=None, col_2=None, fs=None, swap=False):
    """Devuelve (muestras[(emg1, emg2)] a 200 Hz, descripcion)."""
    ruta, ini, fin = _partir_ruta(texto)
    if not os.path.isfile(ruta):
        raise ErrorDatos(f"No existe el archivo: {ruta}")
    with open(ruta, newline="", encoding="utf-8-sig", errors="replace") as f:
        lineas = [l.strip() for l in f if l.strip() and not l.lstrip().startswith("#")]
    if len(lineas) < 2:
        raise ErrorDatos(f"{ruta}: casi vacio")
    sep = max([",", ";", "\t"], key=lambda s: lineas[0].count(s))
    filas = list(csv.reader(lineas, delimiter=sep))
    primera = [c.strip() for c in filas[0]]
    hay_cab = any(_num(c) is None for c in primera)
    ncols = len(primera)
    if hay_cab:
        nombres = [c.lower() for c in primera]
        filas = filas[1:]
        i_t = _elegir_col(nombres, r"^(t|t_ms|ms|time|tiempo|timestamp|t_s)\b|^t_", col_t)
        i_1 = _elegir_col(nombres, r"emg1|bicep|ch1|canal ?1|^a1$", col_1)
        i_2 = _elegir_col(nombres, r"emg2|tricep|ch2|canal ?2|^a0$", col_2)
        if i_1 is None or i_2 is None:      # sin nombres reconocibles: ultimas dos columnas
            if ncols < 2:
                raise ErrorDatos(f"{ruta}: hacen falta al menos 2 columnas")
            i_1, i_2 = ncols - 2, ncols - 1
            if i_t is None and ncols >= 3:
                i_t = 0
    else:
        nombres = [str(i) for i in range(ncols)]
        i_1 = int(col_1) if col_1 else ncols - 2
        i_2 = int(col_2) if col_2 else ncols - 1
        i_t = int(col_t) if col_t else (0 if ncols >= 3 else None)
    if ncols < 2:
        raise ErrorDatos(f"{ruta}: hacen falta al menos 2 columnas")

    T, A, B, malas = [], [], [], 0
    for r in filas:
        try:
            a, b = float(r[i_1]), float(r[i_2])
            t = float(r[i_t]) if i_t is not None else None
        except (ValueError, IndexError):
            malas += 1
            continue
        A.append(a)
        B.append(b)
        if t is not None:
            T.append(t)
    if len(A) < 10:
        raise ErrorDatos(f"{ruta}: muy pocas filas validas ({len(A)})")

    if T:
        dts = sorted(T[i + 1] - T[i] for i in range(len(T) - 1))
        med = dts[len(dts) // 2]
        if med <= 0:
            raise ErrorDatos(f"{ruta}: la columna de tiempo no avanza")
        T = [t * 1000.0 for t in T] if med < 0.1 else T       # segundos -> ms
        if any(T[i + 1] < T[i] for i in range(len(T) - 1)):
            raise ErrorDatos(f"{ruta}: el tiempo no es creciente (columna {nombres[i_t]})")
        fs_orig = 1000.0 / (med * (1000.0 if med < 0.1 else 1.0))
        a, b = _remuestrear_tiempo(T, A, B)
    else:
        fs_orig = float(fs or FS)
        a, b = _remuestrear_indice(A, B, fs_orig)

    ra = [int(round(min(4095, max(0, v)))) for v in a]
    rb = [int(round(min(4095, max(0, v)))) for v in b]
    if swap:
        ra, rb = rb, ra
    mx = max(max(ra), max(rb))
    avisos = []
    if mx <= 100:
        avisos.append("valores <= 100: parece EMG ya normalizado o en voltios; el firmware espera ADC crudo (0-4095)")
    if max(max(A), max(B)) > 4095:
        avisos.append("hay valores > 4095 (se recortan)")
    if malas:
        avisos.append(f"{malas} filas ilegibles omitidas")

    muestras = list(zip(ra, rb))
    if ini is not None:
        muestras = muestras[int(ini * FS):int(fin * FS)]
        if not muestras:
            raise ErrorDatos(f"{ruta}: el rango {ini}-{fin} s queda vacio")
    desc = (f"{os.path.basename(ruta)}: {len(muestras)} muestras ({len(muestras) / FS:.1f} s)"
            f"{' [CANALES INTERCAMBIADOS]' if swap else ''} | "
            f"emg1='{nombres[i_1]}' emg2='{nombres[i_2]}' t={'-' if i_t is None else nombres[i_t]} "
            f"fs_orig={fs_orig:.0f} Hz | emg1 {min(ra)}-{max(ra)}  emg2 {min(rb)}-{max(rb)}")
    if avisos:
        desc += "\n      AVISO: " + "; ".join(avisos)
    return muestras, desc


def _remuestrear_tiempo(T, A, B):
    dts = sorted(T[i + 1] - T[i] for i in range(len(T) - 1))
    med = dts[len(dts) // 2]
    n = int((T[-1] - T[0]) / 5.0) + 1
    outa, outb = [], []
    if med <= 2.5:                              # mas rapido que 200 Hz: media por intervalo de 5 ms
        j = 0
        for k in range(n):
            t1 = T[0] + (k + 1) * 5.0
            sa = sb = c = 0
            while j < len(T) and T[j] < t1:
                sa += A[j]; sb += B[j]; c += 1; j += 1
            if c:
                outa.append(sa / c); outb.append(sb / c)
            else:
                outa.append(outa[-1] if outa else A[0]); outb.append(outb[-1] if outb else B[0])
    else:                                       # mantener ultimo valor
        for k in range(n):
            j = max(0, bisect.bisect_right(T, T[0] + k * 5.0) - 1)
            outa.append(A[j]); outb.append(B[j])
    return outa, outb


def _remuestrear_indice(A, B, fs):
    if abs(fs - FS) < 1e-6:
        return A, B
    n = int(len(A) * FS / fs)
    outa, outb = [], []
    for k in range(n):
        lo = int(k * fs / FS)
        hi = max(lo + 1, int((k + 1) * fs / FS))
        seg_a, seg_b = A[lo:hi], B[lo:hi]
        outa.append(sum(seg_a) / len(seg_a)); outb.append(sum(seg_b) / len(seg_b))
    return outa, outb


# ----------------------------------------------------------------------------
# Calibracion esperada (misma formula que calibracion.c)
# ----------------------------------------------------------------------------
def _f32(x):
    return struct.unpack("f", struct.pack("f", x))[0]


def _percentil(x, p):
    s = sorted(x)
    idx = int(_f32(_f32(_f32(p) * _f32(len(s) - 1)) + _f32(0.5)))
    return s[idx]


def _p95_suave(x):
    ma, suma = [], 0.0
    for i, v in enumerate(x):
        suma += v
        if i >= N_MEDIA:
            suma -= x[i - N_MEDIA]
        if i >= N_MEDIA - 1:
            ma.append(suma / N_MEDIA)
    return _percentil(ma, 0.95)


def calibracion_esperada(seg_reposo, seg_b, seg_t):
    ch = lambda seg, c: [float(m[c]) for m in seg[N_SETTLE:N_FASE]]
    base = [_percentil(ch(seg_reposo, c), 0.50) for c in range(2)]
    esc = [max(_p95_suave(ch(seg_b, 0)) - base[0], 10.0), max(_p95_suave(ch(seg_t, 1)) - base[1], 10.0)]
    esc = [max(e, ESCALA_MIN) for e in esc]
    return base, esc


def _actividad(seg, c):
    return _p95_suave([float(m[c]) for m in seg[N_SETTLE:N_FASE]])


def segmento_calibracion(muestras, nombre, fase, auto=True):
    """Devuelve 1200 muestras (1 s de acomodo + 5 s). Con auto y archivo mas largo de 6 s elige
    el tramo con mas actividad en el canal (biceps/triceps) o el mas quieto (reposo)."""
    if len(muestras) < N_FASE:
        print(f"   AVISO: '{nombre}' dura {len(muestras) / FS:.1f} s y la calibracion necesita {N_FASE / FS:.0f} s: se repite en bucle")
        return (muestras * (N_FASE // len(muestras) + 1))[:N_FASE], 0
    if not auto or len(muestras) == N_FASE or _partir_ruta(nombre)[1] is not None:
        return muestras[:N_FASE], 0
    mejor, ini_mejor = None, 0
    for ini in range(0, len(muestras) - N_FASE + 1, 50):
        seg = muestras[ini:ini + N_FASE]
        if fase == "reposo":
            v = -max(_actividad(seg, 0), _actividad(seg, 1))        # mas quieto = mejor
        else:
            v = _actividad(seg, 0 if fase == "biceps" else 1)
        if mejor is None or v > mejor:
            mejor, ini_mejor = v, ini
    return muestras[ini_mejor:ini_mejor + N_FASE], ini_mejor


def perfil_normalizado(muestras, base, esc, maxn=30):
    """Media por segundo de cada canal en la escala que ve el modelo (100 = contraccion maxima)."""
    n = min(len(muestras) // FS, maxn)
    res = []
    for i in range(n):
        seg = muestras[i * FS:(i + 1) * FS]
        res.append(tuple(round(100.0 * max(0.0, sum(m[c] for m in seg) / FS - base[c]) / esc[c]) for c in range(2)))
    return res


def perfil_por_segundo(muestras):
    n = len(muestras) // FS
    return [(round(sum(m[0] for m in muestras[i * FS:(i + 1) * FS]) / FS),
             round(sum(m[1] for m in muestras[i * FS:(i + 1) * FS]) / FS)) for i in range(n)]


# ----------------------------------------------------------------------------
# Comunicacion con la placa
# ----------------------------------------------------------------------------
class Placa:
    def __init__(self, puerto, baud, carpeta, sello):
        import serial
        self.ser = serial.Serial()
        self.ser.port, self.ser.baudrate, self.ser.timeout = puerto, baud, 0.05
        self.ser.write_timeout = 3
        self.ser.dtr = False        # evita reiniciar la placa al abrir (si igual se reinicia, no pasa nada: se espera la pista)
        self.ser.rts = False
        self.ser.open()
        self.eventos = queue.Queue()
        self.filas = []             # (indice_archivo, segundos_desde_inicio_archivo, linea)
        self.archivo_actual = -1
        self.t_archivo0 = 0.0
        self.parar = False
        self.t0 = time.perf_counter()
        self.f_csv = open(os.path.join(carpeta, f"telemetria_{sello}.csv"), "w", encoding="utf-8")
        self.f_msg = open(os.path.join(carpeta, f"mensajes_{sello}.txt"), "w", encoding="utf-8")
        self.cabecera = False
        self.ultimo_estado = None
        self.ultimo_print = 0.0
        self.hilo = threading.Thread(target=self._leer, daemon=True)
        self.hilo.start()

    def _leer(self):
        buf = b""
        while not self.parar:
            try:
                datos = self.ser.read(512)
            except Exception as e:                  # puerto desconectado
                self.eventos.put(("error", str(e)))
                return
            if not datos:
                continue
            buf += datos
            while b"\n" in buf:
                linea, buf = buf.split(b"\n", 1)
                self._linea(linea.decode("utf-8", "replace").strip("\r \x00"))

    def _linea(self, l):
        if not l:
            return
        ahora = time.perf_counter()
        if l.startswith("t_ms,p_biceps"):
            if not self.cabecera:
                self.f_csv.write(l + "\n")
                self.cabecera = True
        elif RE_TELEM.match(l):
            self.f_csv.write(l + "\n")
            f = l.split(",")
            self.filas.append((self.archivo_actual, ahora - self.t_archivo0, l))
            clave = (f[4], f[5], f[6])
            if clave != self.ultimo_estado or ahora - self.ultimo_print > 2.0:
                self.ultimo_estado, self.ultimo_print = clave, ahora
                print(f"  [{ahora - self.t0:7.1f}s] estado={f[4]:<8} comando={f[5]:<8} articulacion={f[6]:<6} "
                      f"p(bic/rep/tri)={f[1]}/{f[2]}/{f[3]}")
        else:
            self.f_msg.write(f"{ahora - self.t0:9.3f}  {l}\n")
            self.f_msg.flush()
            print(f"  {l}")
            u = l.upper()
            if "PULSA EL BOTON" in u:
                for i, n in enumerate(FASES):
                    if n in u:
                        self.eventos.put(("cue", i))
            elif l.startswith("# Calibrado"):
                self.eventos.put(("calibrado", l))
            elif l.startswith("# REPLAY:") and "recibidas=" in l:
                self.eventos.put(("stats", l))
        self.f_csv.flush()

    def enviar(self, txt):
        import serial
        try:
            self.ser.write(txt.encode())
        except serial.SerialTimeoutException:
            raise ErrorDatos("La placa no esta leyendo lo que le envia el PC (timeout al escribir en el puerto). "
                             "Comprueba que el firmware flasheado es el ultimo (replay.c con REPLAY_RX_USB_JTAG 1) "
                             "y que ningun otro programa usa el puerto.")

    def cerrar(self):
        self.parar = True
        time.sleep(0.1)
        try:
            self.ser.close()
        finally:
            self.f_csv.close()
            self.f_msg.close()


def transmitir(placa, muestras, marcas_archivo=None, botones=None, etiqueta=""):
    """Manda las muestras a 200 Hz exactos (reloj del PC). Devuelve (retraso_max_ms, n_retrasos_>5ms)."""
    marcas_archivo = marcas_archivo or {}
    botones = set(botones or [])
    t0 = time.perf_counter()
    peor, tarde = 0.0, 0
    for k, (a, b) in enumerate(muestras):
        objetivo = t0 + k * PERIODO
        while True:
            falta = objetivo - time.perf_counter()
            if falta <= 0:
                break
            if falta > 0.002:
                time.sleep(falta - 0.0015)
        retraso = time.perf_counter() - objetivo
        if retraso > peor:
            peor = retraso
        if retraso > PERIODO:
            tarde += 1
        if k in marcas_archivo:
            placa.archivo_actual = marcas_archivo[k]
            placa.t_archivo0 = time.perf_counter()
        if k in botones:
            placa.enviar("B\n")
        placa.enviar(f"S,{a},{b}\n")
    return peor * 1000.0, tarde


def esperar_evento(placa, tipos, timeout):
    fin = time.perf_counter() + timeout
    while True:
        resto = fin - time.perf_counter()
        if resto <= 0:
            return None
        try:
            ev = placa.eventos.get(timeout=min(resto, 0.5))
        except queue.Empty:
            continue
        if ev[0] == "error":
            raise ErrorDatos(f"Se perdio la conexion con la placa: {ev[1]}")
        if ev[0] in tipos:
            return ev


# ----------------------------------------------------------------------------
# Resumen
# ----------------------------------------------------------------------------
def resumen(placa, nombres, esperados, descartar):
    out = []
    por_archivo = {}
    for idx, t, linea in placa.filas:
        if idx >= 0 and t >= descartar:
            por_archivo.setdefault(idx, []).append(linea.split(","))
    for idx, nombre in enumerate(nombres):
        filas = por_archivo.get(idx, [])
        if not filas:
            out.append(f"{nombre}: sin ventanas evaluadas (archivo muy corto o descartar demasiado grande)")
            continue
        n = len(filas)
        def pct(col, val):
            return 100.0 * sum(1 for f in filas if f[col] == val) / n
        txt = (f"{nombre}: {n} ventanas | estado REST {pct(4, 'REST'):.0f}% BICEPS {pct(4, 'BICEPS'):.0f}% "
               f"TRICEPS {pct(4, 'TRICEPS'):.0f}% | comando NONE {pct(5, 'NONE'):.0f}% "
               f"MOVE_POS {pct(5, 'MOVE_POS'):.0f}% MOVE_NEG {pct(5, 'MOVE_NEG'):.0f}%")
        esp = esperados[idx] if idx < len(esperados) else None
        if esp:
            txt += f" | esperado {esp.upper()}: acierto {pct(4, {'reposo': 'REST', 'biceps': 'BICEPS', 'triceps': 'TRICEPS'}[esp]):.0f}%"
        out.append(txt)
    return out


# ----------------------------------------------------------------------------
def main():
    try:
        sys.stdout.reconfigure(errors="replace")
    except Exception:
        pass
    ap = argparse.ArgumentParser(description="Reproduce grabaciones de EMG hacia la placa (modo REPLAY).",
                                 formatter_class=argparse.RawDescriptionHelpFormatter,
                                 epilog="Rangos: cualquier archivo acepta 'ruta.csv@inicio-fin' en segundos, ej. prueba_mvc.csv@3-9")
    ap.add_argument("--puerto", help="COM5, /dev/ttyACM0, ... (no hace falta con --solo-validar)")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--reposo", required=True, help="grabacion en reposo para calibrar (>= 6 s)")
    ap.add_argument("--mvc-biceps", required=True, help="grabacion con contraccion maxima de biceps (>= 6 s)")
    ap.add_argument("--mvc-triceps", required=True, help="grabacion con contraccion maxima de triceps (>= 6 s)")
    ap.add_argument("--prueba", nargs="+", required=True, help="grabaciones a reproducir, en orden")
    ap.add_argument("--esperado", nargs="+", choices=["reposo", "biceps", "triceps", "-"],
                    help="clase esperada de cada archivo de --prueba (para calcular el acierto)")
    ap.add_argument("--cambiar-articulacion", nargs="+", type=float, default=[], metavar="SEG",
                    help="segundos (desde el inicio de la prueba) en que se pulsa el boton: CODO->MUNECA->PINZA")
    ap.add_argument("--cola-reposo", type=float, default=1.5, help="segundos de reposo al final para que el brazo se detenga (def. 1.5)")
    ap.add_argument("--descartar", type=float, default=1.2, help="s iniciales de cada archivo que no cuentan en el resumen (def. 1.2)")
    ap.add_argument("--col-t"), ap.add_argument("--col-emg1"), ap.add_argument("--col-emg2")
    ap.add_argument("--fs", type=float, help="frecuencia del CSV si no trae columna de tiempo (def. 200)")
    ap.add_argument("--salida", default="replay_out")
    ap.add_argument("--intercambiar-canales", action="store_true",
                    help="intercambia emg1 y emg2 en TODOS los archivos (para sesiones grabadas con los sensores cruzados)")
    ap.add_argument("--sin-auto-tramo", action="store_true",
                    help="calibrar con los primeros 6 s de cada archivo en vez de elegir el mejor tramo")
    ap.add_argument("--solo-validar", action="store_true", help="solo lee los CSV y muestra lo que enviaria; no abre el puerto")
    ap.add_argument("--si", action="store_true", help="no pedir confirmacion antes de mover motores")
    a = ap.parse_args()

    if not a.solo_validar and not a.puerto:
        ap.error("falta --puerto (o usa --solo-validar)")
    esperados = [None if e == "-" else e for e in (a.esperado or [])]
    if esperados and len(esperados) != len(a.prueba):
        ap.error("--esperado debe tener un valor por cada archivo de --prueba")

    # ---- cargar datos
    print("Leyendo grabaciones:")
    try:
        kw = dict(col_t=a.col_t, col_1=a.col_emg1, col_2=a.col_emg2, fs=a.fs, swap=a.intercambiar_canales)
        datos = {}
        for clave, ruta in [("reposo", a.reposo), ("biceps", a.mvc_biceps), ("triceps", a.mvc_triceps)]:
            m, d = cargar_csv(ruta, **kw)
            print(f" - calibracion {clave}: {d}")
            prof = perfil_por_segundo(m)
            print("      media por segundo  emg1: " + " ".join(f"{p[0]:>4}" for p in prof))
            print("                         emg2: " + " ".join(f"{p[1]:>4}" for p in prof))
            datos[clave], ini = segmento_calibracion(m, ruta, clave, auto=not a.sin_auto_tramo)
            print(f"      tramo usado: desde {ini / FS:.2f} s hasta {(ini + N_FASE) / FS:.2f} s "
                  f"(la placa descarta el primer segundo)")
        prueba, nombres, marcas, pos, por_archivo = [], [], {}, 0, []
        for i, ruta in enumerate(a.prueba):
            m, d = cargar_csv(ruta, **kw)
            print(f" - prueba {i + 1}: {d}")
            marcas[pos] = i
            nombres.append(os.path.basename(_partir_ruta(ruta)[0]))
            por_archivo.append(m)
            prueba += m
            pos += len(m)
    except ErrorDatos as e:
        sys.exit(f"ERROR: {e}")

    cola = [datos["reposo"][N_SETTLE + (k % N_CAL)] for k in range(int(a.cola_reposo * FS))]
    marcas[len(prueba)] = -1
    botones = [int(t * FS) for t in a.cambiar_articulacion]
    if any(b >= len(prueba) for b in botones):
        sys.exit("ERROR: --cambiar-articulacion tiene un instante fuera de la duracion de la prueba")
    base, esc = calibracion_esperada(datos["reposo"], datos["biceps"], datos["triceps"])
    print(f"\nCalibracion esperada: base=({base[0]:.0f}, {base[1]:.0f}) escala=({esc[0]:.0f}, {esc[1]:.0f})")
    print("Lo que vera el modelo en cada prueba (media por segundo, 100 = contraccion maxima de la calibracion):")
    for nom, m in zip(nombres, por_archivo):
        pn = perfil_normalizado(m, base, esc)
        print(f"  {nom}")
        print("     emg1 (biceps):  " + " ".join(f"{p[0]:>3}" for p in pn))
        print("     emg2 (triceps): " + " ".join(f"{p[1]:>3}" for p in pn))
    print(f"Prueba: {len(prueba) / FS:.1f} s + cola de reposo {len(cola) / FS:.1f} s"
          f"{'  | cambios de articulacion en ' + ', '.join(f'{t:g}s' for t in a.cambiar_articulacion) if botones else ''}")
    if a.solo_validar:
        return

    # ---- confirmacion
    if not a.si:
        print("\nLos MOTORES SE MOVERAN segun estas grabaciones. Sujeta el brazo, comprueba los limites de muneca/pinza")
        print("en motors_config.h y ten a mano la alimentacion de los motores.")
        if input("Pulsa Enter para continuar (Ctrl+C cancela): ") != "":
            pass

    os.makedirs(a.salida, exist_ok=True)
    sello = datetime.now().strftime("%Y%m%d_%H%M%S")
    try:
        placa = Placa(a.puerto, a.baud, a.salida, sello)
    except Exception as e:
        sys.exit(f"ERROR abriendo {a.puerto}: {e}")

    try:
        # ---- calibracion guiada por la placa
        print("\nEsperando la pista de calibracion de la placa (si ya paso la calibracion, pulsa RESET en la placa)...")
        sig, avisado = 0, False
        t_ini = time.perf_counter()
        while True:
            ev = esperar_evento(placa, ("cue", "calibrado"), 2.0)
            if ev is None:
                if time.perf_counter() - t_ini > 60:
                    raise ErrorDatos("La placa no pidio calibracion en 60 s. Pulsa RESET y vuelve a ejecutar.")
                if not avisado and time.perf_counter() - t_ini > 8:
                    print("  ...sin respuesta. Comprueba el puerto, que REPLAY_MODE este en 1 y que el firmware este flasheado; "
                          "si la placa ya paso la calibracion, pulsa RESET.")
                    avisado = True
                continue
            if ev[0] == "calibrado":
                break
            fase = ev[1]
            if fase < sig:
                continue                    # pista repetida de una fase ya enviada
            if fase > sig:
                print(f"  La placa pide {FASES[fase]} (se salta lo anterior)")
            print(f"\n>> Calibracion {FASES[fase]}: enviando {N_FASE / FS:.0f} s de datos...")
            seg = datos[["reposo", "biceps", "triceps"][fase]]
            placa.enviar("F\nB\n")
            transmitir(placa, seg)
            sig = fase + 1
        # esperar linea "# Calibrado" si no se leyo aun
        m = RE_CAL.search(ev[1])
        if m:
            got = [float(x) for x in m.groups()]
            exp = [base[0], base[1], esc[0], esc[1]]
            if all(abs(g - e) <= 2.0 for g, e in zip(got, exp)):
                print("   OK: la calibracion de la placa coincide con el calculo del PC (los datos llegan integros).")
            else:
                print(f"   AVISO: la placa calibro {got} y el PC esperaba {[round(x) for x in exp]}. "
                      "Si difiere mucho, hubo perdida de muestras o la placa recibio otra fase.")

        # ---- prueba
        print(f"\n>> Transmitiendo la prueba ({len(prueba) / FS:.0f} s)... Ctrl+C para parar")
        placa.enviar("F\nR\n")
        todo = prueba + cola
        interrumpido = False
        try:
            peor, tarde = transmitir(placa, todo, marcas_archivo=marcas, botones=botones)
        except KeyboardInterrupt:
            interrumpido = True
            print("\nInterrumpido: mando reposo para que los motores se detengan...")
            placa.archivo_actual = -1
            transmitir(placa, cola[:200] if len(cola) >= 200 else cola)
            peor = tarde = float("nan")
        placa.enviar("Q\n")            # justo al terminar el envio: las cuentas solo cubren la prueba
        ev = esperar_evento(placa, ("stats",), 2.0)
        time.sleep(0.5)                 # ultimas ventanas de telemetria

        print("\n===== RESUMEN =====")
        if not interrumpido:
            print(f"Envio: retraso maximo del reloj del PC {peor:.1f} ms; muestras con >5 ms de retraso: {tarde}")
        if ev is None:
            print("(la placa no respondio a la consulta de estadisticas)")
        for l in resumen(placa, nombres, esperados, a.descartar):
            print(l)
        print(f"\nTelemetria: {os.path.join(a.salida, f'telemetria_{sello}.csv')}  (mismo formato que imprime el firmware)")
        print(f"Mensajes de la placa (# AVISO / # FALLO ...): {os.path.join(a.salida, f'mensajes_{sello}.txt')}")
    except ErrorDatos as e:
        print(f"ERROR: {e}")
    finally:
        placa.cerrar()


if __name__ == "__main__":
    main()
