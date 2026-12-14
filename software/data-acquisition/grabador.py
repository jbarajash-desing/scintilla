#!/usr/bin/env python3
"""Lee los 2 canales EMG por el puerto serial, los grafica y graba en CSV.

La ESP32 envia a 200 Hz lineas:   t_ms,emg1,emg2
El CSV que se guarda es:          timestamp,emg1,emg2
  - timestamp en ms, empezando en 0 en cada toma (formato que entiende Edge Impulse)
  - emg1 = biceps (A0), emg2 = triceps (A1), cuentas crudas del ADC (0-4095)

Requiere: pyserial y tkinter.
"""
import collections
import csv
import queue
import threading
import tkinter as tk
from datetime import datetime
from pathlib import Path
from tkinter import messagebox, ttk

import serial
from serial.tools import list_ports

BAUD = 115200                 # el USB nativo de la XIAO lo ignora; no estorba
FS_HZ = 200                   # debe coincidir con SAMPLE_PERIOD_MS del firmware
PERIODO_MS = 1000 // FS_HZ
ADC_MAX = 4095
UMBRAL_SATURACION = 4090      # arriba de esto el ADC esta saturado
COLUMNAS = ["t_ms", "emg1", "emg2"]          # lo que llega de la ESP32
COLUMNAS_CSV = ["timestamp", "emg1", "emg2"]  # lo que se guarda

# (titulo, canales) de cada grafica
GRAFICAS = [("EMG (ADC, cuentas)", ["emg1", "emg2"])]
COLORES = ["#1f77b4", "#d62728", "#2ca02c", "#ff7f0e", "#9467bd", "#17becf"]
ACCIONES = ["reposo", "biceps", "triceps", "ambos"]


def parsear(linea):
    """Devuelve [t_ms, emg1, emg2] (enteros) si la linea es de datos; si no, None."""
    campos = linea.strip().split(",")
    if len(campos) != len(COLUMNAS):
        return None
    try:
        return [int(c) for c in campos]
    except ValueError:
        return None           # encabezado, logs de ESP-IDF o lineas cortadas


class App:
    def __init__(self, root):
        self.root = root
        root.title("Grabador EMG")
        self.ser = None
        self.hilo = None
        self.activo = threading.Event()
        self.candado = threading.Lock()   # protege historia y archivo CSV
        self.eventos = queue.Queue()      # hilo lector -> interfaz
        self.historia = collections.deque(maxlen=FS_HZ * 30)   # 30 s
        self.congelado = None             # copia de los datos al pausar
        self.ultimo = None

        # Estado de la grabacion (se modifica siempre con self.candado)
        self.archivo = None
        self.escritor = None
        self.grabando = False             # True = el hilo lector escribe muestras
        self.t0 = None                    # t_ms de la primera muestra de la toma
        self.limite_ms = 0                # 0 = sin limite (se detiene a mano)
        self.muestras = 0
        self.huecos = 0                   # muestras perdidas (saltos en t_ms)
        self.saturadas = 0
        self.rel_ms = 0
        self.cuenta_id = None             # after() de la cuenta regresiva

        # ---- Fila 1: conexion y grafica ----
        barra = ttk.Frame(root, padding=(8, 8, 8, 2))
        barra.pack(fill="x")
        self.puerto = ttk.Combobox(barra, width=20)
        self.puerto.pack(side="left")
        ttk.Button(barra, text="Actualizar", command=self.listar).pack(side="left", padx=4)
        self.btn_con = ttk.Button(barra, text="Conectar", command=self.conectar)
        self.btn_con.pack(side="left", padx=4)

        ttk.Label(barra, text="Ventana (s):").pack(side="left", padx=(16, 4))
        self.ventana_s = ttk.Combobox(barra, width=4, state="readonly",
                                      values=["2", "5", "10", "30"])
        self.ventana_s.set("5")
        self.ventana_s.pack(side="left")
        self.btn_pausa = ttk.Button(barra, text="Pausar grafica", command=self.pausar)
        self.btn_pausa.pack(side="left", padx=4)
        self.escala_fija = tk.BooleanVar(value=True)
        ttk.Checkbutton(barra, text="Escala fija 0-4095",
                        variable=self.escala_fija).pack(side="left", padx=4)

        # ---- Fila 2: parametros de la toma ----
        toma = ttk.Frame(root, padding=(8, 2, 8, 8))
        toma.pack(fill="x")
        self.sujeto = tk.StringVar(value="S01")
        self.accion = tk.StringVar(value="reposo")
        self.duracion = tk.StringVar(value="10")
        self.cuenta = tk.StringVar(value="3")
        ttk.Label(toma, text="Sujeto:").pack(side="left")
        ttk.Entry(toma, textvariable=self.sujeto, width=5).pack(side="left", padx=(2, 8))
        ttk.Label(toma, text="Accion:").pack(side="left")
        ttk.Combobox(toma, textvariable=self.accion, width=10,
                     values=ACCIONES).pack(side="left", padx=(2, 8))
        ttk.Label(toma, text="Duracion (s, 0=manual):").pack(side="left")
        ttk.Entry(toma, textvariable=self.duracion, width=4).pack(side="left", padx=(2, 8))
        ttk.Label(toma, text="Cuenta (s):").pack(side="left")
        ttk.Entry(toma, textvariable=self.cuenta, width=3).pack(side="left", padx=(2, 8))
        self.btn_rec = ttk.Button(toma, text="Grabar", command=self.grabar, state="disabled")
        self.btn_rec.pack(side="left", padx=4)

        self.estado = tk.StringVar(value="Desconectado")
        ttk.Label(root, textvariable=self.estado, padding=8).pack(side="bottom", fill="x")

        cuerpo = ttk.Frame(root)
        cuerpo.pack(fill="both", expand=True)

        # Panel lateral: casilla para mostrar cada canal y su valor actual
        tabla = ttk.Frame(cuerpo, padding=8)
        tabla.pack(side="left", fill="y")
        self.valores = {}
        self.visible = {}
        fila = 0
        for titulo, canales in GRAFICAS:
            ttk.Label(tabla, text=titulo).grid(row=fila, column=0, columnspan=2, sticky="w")
            fila += 1
            for color, nombre in zip(COLORES, canales):
                ver = tk.BooleanVar(value=True)
                tk.Checkbutton(tabla, text=nombre, variable=ver, fg=color,
                               pady=0).grid(row=fila, column=0, sticky="w")
                v = tk.StringVar(value="-")
                ttk.Label(tabla, textvariable=v, width=9, anchor="e").grid(row=fila, column=1)
                self.visible[nombre] = ver
                self.valores[nombre] = v
                fila += 1
        ttk.Label(tabla, text="t_ms").grid(row=fila, column=0, sticky="w")
        self.valores["t_ms"] = tk.StringVar(value="-")
        ttk.Label(tabla, textvariable=self.valores["t_ms"], width=9,
                  anchor="e").grid(row=fila, column=1)

        self.lienzo = tk.Canvas(cuerpo, width=800, height=400, bg="white",
                                highlightthickness=0)
        self.lienzo.pack(side="left", fill="both", expand=True)

        self.listar()
        root.protocol("WM_DELETE_WINDOW", self.cerrar)
        self.refrescar()

    # ------------------------------------------------------------ conexion
    def listar(self):
        puertos = [p.device for p in list_ports.comports()]
        usb = [p for p in puertos if "ACM" in p or "USB" in p or "COM" in p]
        self.puerto["values"] = puertos
        if usb:
            self.puerto.set(usb[0])

    def conectar(self):
        if self.ser:
            self.desconectar()
            return
        try:
            self.ser = serial.Serial(self.puerto.get(), BAUD, timeout=0.5)
        except (serial.SerialException, ValueError) as e:
            messagebox.showerror("Puerto", str(e))
            return
        with self.candado:
            self.historia.clear()
        self.activo.set()
        self.hilo = threading.Thread(target=self.leer, daemon=True)
        self.hilo.start()
        self.btn_con["text"] = "Desconectar"
        self.btn_rec["state"] = "normal"
        self.estado.set("Conectado")

    def desconectar(self):
        self.activo.clear()
        if self.hilo:
            self.hilo.join(timeout=2)
        self.cancelar_cuenta()
        self.detener()
        if self.ser:
            self.ser.close()
            self.ser = None
        self.btn_con["text"] = "Conectar"
        self.btn_rec["state"] = "disabled"

    def leer(self):
        """Hilo de lectura: guarda cada muestra apenas llega."""
        try:
            while self.activo.is_set():
                muestra = parsear(self.ser.readline().decode(errors="ignore"))
                if muestra is None:
                    continue
                self.ultimo = muestra
                t, emg1, emg2 = muestra
                with self.candado:
                    previo = self.historia[-1][0] if self.historia else None
                    if previo is not None and t < previo:
                        # La ESP32 se reinicio: el tiempo vuelve a empezar
                        self.historia.clear()
                        previo = None
                        if self.grabando:
                            self.grabando = False
                            self.eventos.put(("reinicio", None))
                    self.historia.append(muestra)

                    if not self.grabando:
                        continue
                    if self.t0 is None:
                        self.t0 = t
                    rel = t - self.t0
                    if self.limite_ms and rel >= self.limite_ms:
                        self.grabando = False         # toma completa
                        self.eventos.put(("fin", None))
                        continue
                    if rel > 0 and previo is not None and t - previo > 1.5 * PERIODO_MS:
                        self.huecos += round((t - previo) / PERIODO_MS) - 1
                    if emg1 >= UMBRAL_SATURACION or emg2 >= UMBRAL_SATURACION:
                        self.saturadas += 1
                    self.escritor.writerow([rel, emg1, emg2])
                    self.muestras += 1
                    self.rel_ms = rel
        except (serial.SerialException, OSError) as e:
            self.eventos.put(("error", str(e)))

    # ------------------------------------------------------------ grabacion
    def grabar(self):
        if self.archivo:                      # toma en curso: detener a mano
            self.detener()
            return
        if self.cuenta_id is not None:        # cuenta regresiva: cancelar
            self.cancelar_cuenta()
            self.estado.set("Cuenta cancelada")
            return
        try:
            duracion = float(self.duracion.get())
            cuenta = int(self.cuenta.get())
            if duracion < 0 or cuenta < 0:
                raise ValueError
        except ValueError:
            messagebox.showerror("Parametros",
                                 "Duracion y cuenta deben ser numeros >= 0.")
            return
        self.limite_ms = int(duracion * 1000)
        self.btn_rec["text"] = "Cancelar"
        self.contar(cuenta)

    def contar(self, restante):
        if restante > 0:
            self.estado.set(f"Preparate ({self.accion.get()}): {restante}...")
            self.cuenta_id = self.root.after(1000, self.contar, restante - 1)
        else:
            self.cuenta_id = None
            self.iniciar_archivo()

    def cancelar_cuenta(self):
        if self.cuenta_id is not None:
            self.root.after_cancel(self.cuenta_id)
            self.cuenta_id = None
            self.btn_rec["text"] = "Grabar"

    def iniciar_archivo(self):
        carpeta = Path(__file__).resolve().parents[2] / "ml" / "data" / "raw"
        carpeta.mkdir(parents=True, exist_ok=True)
        marca = datetime.now().strftime("%Y%m%d-%H%M%S")
        nombre = carpeta / f"{self.sujeto.get()}_{self.accion.get()}_{marca}.csv"
        try:
            archivo = open(nombre, "w", newline="")
        except OSError as e:
            self.btn_rec["text"] = "Grabar"
            messagebox.showerror("Archivo", str(e))
            return
        with self.candado:
            self.archivo = archivo
            self.escritor = csv.writer(archivo)
            self.escritor.writerow(COLUMNAS_CSV)
            self.muestras = self.huecos = self.saturadas = self.rel_ms = 0
            self.t0 = None
            self.grabando = True
        self.btn_rec["text"] = "Detener"
        self.root.bell()

    def detener(self, descartar=False):
        with self.candado:
            self.grabando = False
            if not self.archivo:
                return
            ruta = Path(self.archivo.name)
            self.archivo.close()
            self.archivo = self.escritor = None
            muestras, huecos, sat = self.muestras, self.huecos, self.saturadas
        self.btn_rec["text"] = "Grabar"
        self.root.bell()
        if descartar:
            ruta.unlink(missing_ok=True)
            self.estado.set("Toma descartada: la ESP32 se reinicio durante la grabacion")
            return
        aviso = ""
        if huecos:
            aviso += f" | OJO: {huecos} muestras perdidas"
        if sat:
            aviso += f" | OJO: {sat} muestras saturadas (revisa ganancia/divisor)"
        self.estado.set(f"Guardado {ruta.name} ({muestras} muestras, "
                        f"{muestras / FS_HZ:.1f} s){aviso}")

    # ------------------------------------------------------------ grafica
    def pausar(self):
        """Congela la grafica; la lectura y la grabacion siguen."""
        if self.congelado is None:
            with self.candado:
                self.congelado = list(self.historia)
            self.btn_pausa["text"] = "Reanudar grafica"
        else:
            self.congelado = None
            self.btn_pausa["text"] = "Pausar grafica"

    def dibujar(self):
        c = self.lienzo
        c.delete("all")
        if self.congelado is None:
            with self.candado:
                datos = list(self.historia)
        else:
            datos = self.congelado
        ancho, alto = c.winfo_width(), c.winfo_height()
        ventana = float(self.ventana_s.get())
        if datos:
            fin = datos[-1][0]
            datos = [m for m in datos if m[0] >= fin - ventana * 1000]
        x0, x1 = 60, ancho - 10
        alto_g = alto / len(GRAFICAS)

        for g, (titulo, canales) in enumerate(GRAFICAS):
            y0, y1 = g * alto_g + 22, (g + 1) * alto_g - 8
            c.create_text(x0, y0 - 11, text=titulo, anchor="w")
            c.create_rectangle(x0, y0, x1, y1, outline="#bbbbbb")
            activos = [(color, COLUMNAS.index(n)) for color, n in zip(COLORES, canales)
                       if self.visible[n].get()]
            finitos = [m[i] for m in datos for _, i in activos]
            if not finitos:
                continue
            if self.escala_fija.get():
                minimo, maximo = 0, ADC_MAX
            else:
                minimo, maximo = min(finitos), max(finitos)
                margen = (maximo - minimo) * 0.1 or 1.0
                minimo, maximo = minimo - margen, maximo + margen

            for k in range(5):
                y = y1 - (y1 - y0) * k / 4
                c.create_line(x0, y, x1, y, fill="#eeeeee")
                c.create_text(x0 - 4, y, anchor="e",
                              text=f"{minimo + (maximo - minimo) * k / 4:.5g}")

            paso = max(1, len(datos) // max(1, int(x1 - x0)))
            for color, i in activos:
                puntos = []
                for m in datos[::paso]:
                    x = x1 - (fin - m[0]) / (ventana * 1000) * (x1 - x0)
                    y = y1 - (m[i] - minimo) / (maximo - minimo) * (y1 - y0)
                    puntos += [x, min(max(y, y0), y1)]
                if len(puntos) >= 4:
                    c.create_line(puntos, fill=color)

    def refrescar(self):
        if self.ultimo:
            for nombre, valor in zip(COLUMNAS, self.ultimo):
                self.valores[nombre].set(valor)
        if self.archivo:
            falta = ""
            if self.limite_ms:
                falta = f" / {self.limite_ms / 1000:.0f} s"
            self.estado.set(f"Grabando {Path(self.archivo.name).name}: "
                            f"{self.muestras} muestras ({self.rel_ms / 1000:.1f} s{falta}) "
                            f"| perdidas {self.huecos} | saturadas {self.saturadas}")
        while not self.eventos.empty():
            tipo, dato = self.eventos.get()
            if tipo == "fin":
                self.detener()
            elif tipo == "reinicio":
                self.detener(descartar=True)
            elif tipo == "error":
                self.desconectar()
                self.estado.set(f"Error serial: {dato}")
        self.dibujar()
        self.root.after(50, self.refrescar)

    def cerrar(self):
        self.desconectar()
        self.root.destroy()


if __name__ == "__main__":
    ventana = tk.Tk()
    App(ventana)
    ventana.mainloop()
