#!/usr/bin/env python3
"""Lee las IMU y los EMG por el puerto serial, los grafica y graba en CSV.

Requiere: pyserial y tkinter.
"""
import collections
import csv
import math
import queue
import threading
import time
import tkinter as tk
from datetime import datetime
from pathlib import Path
from tkinter import messagebox, ttk

import serial
from serial.tools import list_ports

BAUD = 115200
COLUMNAS = ["t_ms", "emg1", "emg2",
            "ax1", "ay1", "az1", "gx1", "gy1", "gz1",
            "ax2", "ay2", "az2", "gx2", "gy2", "gz2",
            "rel_pitch", "rel_roll"]

# (titulo, canales) de cada grafica
GRAFICAS = [("EMG (ADC)", ["emg1", "emg2"]),
            ("Aceleracion (g)", ["ax1", "ay1", "az1", "ax2", "ay2", "az2"]),
            ("Giro (grados/s)", ["gx1", "gy1", "gz1", "gx2", "gy2", "gz2"]),
            ("Angulo Relativo Kalman (deg)", ["rel_pitch", "rel_roll"])]
COLORES = ["#1f77b4", "#d62728", "#2ca02c", "#ff7f0e", "#9467bd", "#17becf"]


def parsear(linea):
    """Devuelve la lista de campos si la linea es de datos; si no, None."""
    campos = linea.strip().split(",")
    if len(campos) != len(COLUMNAS):
        return None
    try:
        for c in campos:
            float(c)          # acepta "nan"
    except ValueError:
        return None           # encabezado, logs o lineas cortadas
    return campos


class App:
    def __init__(self, root):
        self.root = root
        root.title("Grabador IMU + EMG")
        self.ser = None
        self.hilo = None
        self.activo = threading.Event()
        self.candado = threading.Lock()   # protege el archivo CSV
        self.eventos = queue.Queue()
        self.archivo = None
        self.escritor = None
        self.muestras = 0
        self.ultimo = None
        self.historia = collections.deque(maxlen=6000)   # 30 s a 200 Hz
        self.congelado = None             # copia de los datos al pausar

        barra = ttk.Frame(root, padding=8)
        barra.pack(fill="x")
        self.puerto = ttk.Combobox(barra, width=20)
        self.puerto.pack(side="left")
        ttk.Button(barra, text="Actualizar", command=self.listar).pack(side="left", padx=4)
        self.btn_con = ttk.Button(barra, text="Conectar", command=self.conectar)
        self.btn_con.pack(side="left", padx=4)
        self.btn_rec = ttk.Button(barra, text="Grabar", command=self.grabar, state="disabled")
        self.btn_rec.pack(side="left", padx=4)

        ttk.Label(barra, text="Ventana (s):").pack(side="left", padx=(16, 4))
        self.ventana_s = ttk.Combobox(barra, width=4, state="readonly",
                                      values=["2", "5", "10", "30"])
        self.ventana_s.set("5")
        self.ventana_s.pack(side="left")
        self.btn_pausa = ttk.Button(barra, text="Pausar grafica", command=self.pausar)
        self.btn_pausa.pack(side="left", padx=4)

        self.sujeto = tk.StringVar(value="S01")
        self.accion = tk.StringVar(value="reposo")
        ttk.Entry(barra, textvariable=self.sujeto, width=5).pack(side="left", padx=4)
        ttk.Combobox(barra, textvariable=self.accion, width=10,
                     values=["reposo", "biceps", "triceps", "ambos"]).pack(side="left")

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

        self.lienzo = tk.Canvas(cuerpo, width=800, height=600, bg="white",
                                highlightthickness=0)
        self.lienzo.pack(side="left", fill="both", expand=True)


        self.listar()
        root.protocol("WM_DELETE_WINDOW", self.cerrar)
        self.refrescar()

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

    def leer(self):
        """Hilo de lectura: guarda cada muestra apenas llega."""
        try:
            while self.activo.is_set():
                campos = parsear(self.ser.readline().decode(errors="ignore"))
                if campos is None:
                    continue
                self.ultimo = campos
                muestra = [float(c) for c in campos]
                with self.candado:
                    if self.historia and muestra[0] < self.historia[-1][0]:
                        self.historia.clear()     # la ESP32 se reinicio
                    self.historia.append(muestra)
                    if self.escritor:
                        self.escritor.writerow([f"{time.time():.3f}"] + campos)
                        self.muestras += 1
        except (serial.SerialException, OSError) as e:
            self.eventos.put(str(e))

    def grabar(self):
        if self.archivo:
            self.detener()
            return
        carpeta = Path(__file__).resolve().parents[2] / "ml" / "data" / "raw"
        carpeta.mkdir(parents=True, exist_ok=True)
        marca = datetime.now().strftime("%Y%m%d-%H%M%S")
        nombre = carpeta / f"{self.sujeto.get()}_{self.accion.get()}_{marca}.csv"
        try:
            archivo = open(nombre, "w", newline="")
        except OSError as e:
            messagebox.showerror("Archivo", str(e))
            return
        with self.candado:
            self.archivo = archivo
            self.escritor = csv.writer(archivo)
            self.escritor.writerow(["t_pc_s"] + COLUMNAS)
            self.muestras = 0
        self.btn_rec["text"] = "Detener"

    def detener(self):
        with self.candado:
            if not self.archivo:
                return
            nombre = self.archivo.name
            self.archivo.close()
            self.archivo = self.escritor = None
        self.btn_rec["text"] = "Grabar"
        self.estado.set(f"Guardado {nombre} ({self.muestras} muestras)")

    def desconectar(self):
        self.activo.clear()
        if self.hilo:
            self.hilo.join(timeout=2)
        self.detener()
        if self.ser:
            self.ser.close()
            self.ser = None
        self.btn_con["text"] = "Conectar"
        self.btn_rec["state"] = "disabled"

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
            finitos = [m[i] for m in datos for _, i in activos if math.isfinite(m[i])]
            if not finitos:
                continue
            # Escala automatica segun lo que hay en la ventana
            minimo, maximo = min(finitos), max(finitos)
            margen = (maximo - minimo) * 0.1 or 1.0
            minimo, maximo = minimo - margen, maximo + margen

            for k in range(5):
                y = y1 - (y1 - y0) * k / 4
                c.create_line(x0, y, x1, y, fill="#eeeeee")
                c.create_text(x0 - 4, y, anchor="e",
                              text=f"{minimo + (maximo - minimo) * k / 4:.4g}")

            paso = max(1, len(datos) // max(1, int(x1 - x0)))
            for color, i in activos:
                puntos = []
                for m in datos[::paso] + [[math.nan] * len(COLUMNAS)]:
                    if math.isfinite(m[i]):
                        x = x1 - (fin - m[0]) / (ventana * 1000) * (x1 - x0)
                        y = y1 - (m[i] - minimo) / (maximo - minimo) * (y1 - y0)
                        puntos += [x, y]
                    else:                          # nan corta la linea
                        if len(puntos) >= 4:
                            c.create_line(puntos, fill=color)
                        puntos = []

    def refrescar(self):
        if self.ultimo:
            for nombre, valor in zip(COLUMNAS, self.ultimo):
                self.valores[nombre].set(valor)
        if self.archivo:
            self.estado.set(f"Grabando {self.archivo.name}: {self.muestras} muestras")
        if not self.eventos.empty():
            error = self.eventos.get()
            self.desconectar()
            self.estado.set(f"Error serial: {error}")
        self.dibujar()
        self.root.after(50, self.refrescar)

    def cerrar(self):
        self.desconectar()
        self.root.destroy()


if __name__ == "__main__":
    ventana = tk.Tk()
    App(ventana)
    ventana.mainloop()
