#!/usr/bin/env python3
"""Monitor en tiempo real para Scintilla (ESP32-S3).
Lee líneas CSV desde el puerto serial y grafica probabilidades y articulación activa.
Formato esperado: timestamp,p_biceps,p_reposo,p_triceps,clase,accion,articulacion,id_articulacion
"""
import argparse
from collections import deque
import serial
import matplotlib.pyplot as plt
from matplotlib.animation import FuncAnimation
import matplotlib.patches as patches

MAX_POINTS = 100

ARTICULACIONES = ["CODO", "MUÑECA", "PINZA"]

ALIAS_ARTICULACIONES = {
    "CODO": "CODO",
    "MUNECA": "MUÑECA",
    "MUÑECA": "MUÑECA",
    "PINZA": "PINZA",
}

ID_A_ARTICULACION = {
    1: "CODO",
    2: "MUÑECA",
    3: "MUÑECA",
    4: "PINZA",
}


class ScintillaMonitor:
    def __init__(self, port: str, baudrate: int):
        self.ser = serial.Serial(port, baudrate, timeout=0.05)
        self.ser.reset_input_buffer()

        self.times = deque(maxlen=MAX_POINTS)
        self.prob_biceps = deque(maxlen=MAX_POINTS)
        self.prob_reposo = deque(maxlen=MAX_POINTS)
        self.prob_triceps = deque(maxlen=MAX_POINTS)

        self.last_probs = [0.0, 1.0, 0.0]
        self.last_class = "REPOSO"
        self.last_action = "NONE"
        self.active_joint = "CODO"
        self.active_joint_id = 1
        self.is_moving = False

        self._setup_plot()

    def _setup_plot(self):
        plt.style.use("dark_background")
        self.fig = plt.figure(figsize=(11, 7))
        self.fig.canvas.manager.set_window_title("Scintilla EMG — Monitor en Tiempo Real")
        gs = self.fig.add_gridspec(2, 2, height_ratios=[2.2, 1.2], width_ratios=[1, 2.2], hspace=0.35, wspace=0.22)

        # 1. Barras de probabilidad instantánea
        self.ax_bar = self.fig.add_subplot(gs[0, 0])
        self.bars = self.ax_bar.bar(
            ["BÍCEPS", "REPOSO", "TRÍCEPS"],
            [0, 0, 0],
            color=["#00E5FF", "#9E9E9E", "#FF5252"],
            width=0.55,
        )
        self.ax_bar.set_ylim(0, 1.08)
        self.ax_bar.set_ylabel("Probabilidad")
        self.ax_bar.set_title("Confianza Actual")
        self.ax_bar.grid(axis="y", alpha=0.2)
        self.bar_texts = [
            self.ax_bar.text(bar.get_x() + bar.get_width() / 2, 0.02, "0.00", ha="center", va="bottom", fontsize=9, fontweight="bold")
            for bar in self.bars
        ]

        # 2. Historial temporal de probabilidades
        self.ax_ts = self.fig.add_subplot(gs[0, 1])
        (self.line_b,) = self.ax_ts.plot([], [], label="Bíceps", color="#00E5FF", linewidth=2)
        (self.line_r,) = self.ax_ts.plot([], [], label="Reposo", color="#9E9E9E", linewidth=1.5, linestyle="--")
        (self.line_t,) = self.ax_ts.plot([], [], label="Tríceps", color="#FF5252", linewidth=2)
        self.ax_ts.axhline(0.9, color="#FFD740", linestyle=":", alpha=0.6, label="Umbral (0.90)")
        self.ax_ts.set_ylim(-0.05, 1.08)
        self.ax_ts.set_xlabel("Tiempo (s)")
        self.ax_ts.set_title("Historial de Probabilidades")
        self.ax_ts.legend(loc="upper right", ncol=4, fontsize=8)
        self.ax_ts.grid(True, alpha=0.2)

        # 3. Tarjetas de las 3 articulaciones
        self.ax_joints = self.fig.add_subplot(gs[1, :])
        self.ax_joints.set_xlim(0, 3)
        self.ax_joints.set_ylim(0, 1)
        self.ax_joints.axis("off")
        self.ax_joints.set_title("Articulación Seleccionada y Estado de Actuación", fontsize=11, pad=8)

        self.joint_boxes = {}
        self.joint_labels = {}
        self.joint_status = {}

        for idx, name in enumerate(ARTICULACIONES):
            x0 = idx + 0.08
            rect = patches.FancyBboxPatch(
                (x0, 0.12), 0.84, 0.76,
                boxstyle="round,pad=0.03,rounding_size=0.06",
                linewidth=2,
                edgecolor="#444444",
                facecolor="#1E1E1E",
            )
            self.ax_joints.add_patch(rect)
            self.joint_boxes[name] = rect

            title_txt = self.ax_joints.text(
                x0 + 0.42, 0.62, name,
                ha="center", va="center", fontsize=12, fontweight="bold", color="#AAAAAA"
            )
            status_txt = self.ax_joints.text(
                x0 + 0.42, 0.30, "INACTIVA",
                ha="center", va="center", fontsize=9.5, color="#777777"
            )
            self.joint_labels[name] = title_txt
            self.joint_status[name] = status_txt

    def _parse_line(self, line: str):
        # Ejemplos:
        # 10200,0.996,0.000,0.000,BICEPS,MOVE_POS,CODO,1
        # 442600,0.996,0.000,0.000,BICEPS,MOVE_POS,PINZA,4
        parts = [p.strip() for p in line.split(",")]
        if len(parts) < 8:
            return False
        try:
            t_sec = float(parts[0]) / 1000.0
            p_b = float(parts[1])
            p_r = float(parts[2])
            p_t = float(parts[3])
            cls_name = parts[4].upper()
            action = parts[5].upper()
            raw_joint = parts[6].upper()
            joint_id = int(parts[7])
        except ValueError:
            return False

        self.times.append(t_sec)
        self.prob_biceps.append(p_b)
        self.prob_reposo.append(p_r)
        self.prob_triceps.append(p_t)

        self.last_probs = [p_b, p_r, p_t]
        self.last_class = cls_name
        self.last_action = action
        self.active_joint_id = joint_id

        # Prioriza el nombre de la columna 6 y usa el ID de la columna 7 como respaldo
        if raw_joint in ALIAS_ARTICULACIONES:
            self.active_joint = ALIAS_ARTICULACIONES[raw_joint]
        else:
            self.active_joint = ID_A_ARTICULACION.get(joint_id, "CODO")

        self.is_moving = action not in ("NONE", "STOP", "IDLE", "0")
        return True

    def update(self, _frame):
        updated = False
        while self.ser.in_waiting > 0:
            try:
                raw = self.ser.readline().decode("utf-8", errors="ignore").strip()
                if raw.startswith("#"):
                    print(raw)
                elif raw and self._parse_line(raw):
                    updated = True
            except serial.SerialException:
                break

        if not updated:
            return []

        for bar, txt, val in zip(self.bars, self.bar_texts, self.last_probs):
            bar.set_height(val)
            txt.set_y(min(val + 0.03, 0.98))
            txt.set_text(f"{val:.3f}")

        t_list = list(self.times)
        self.line_b.set_data(t_list, list(self.prob_biceps))
        self.line_r.set_data(t_list, list(self.prob_reposo))
        self.line_t.set_data(t_list, list(self.prob_triceps))
        if len(t_list) > 1:
            self.ax_ts.set_xlim(t_list[0], t_list[-1] + 0.1)

        for name in ARTICULACIONES:
            box = self.joint_boxes[name]
            lbl = self.joint_labels[name]
            st = self.joint_status[name]

            if name == self.active_joint:
                if self.is_moving:
                    color = "#00E676" if "POS" in self.last_action else "#FF9100"
                    box.set_facecolor("#163828" if "POS" in self.last_action else "#3B2510")
                    box.set_edgecolor(color)
                    lbl.set_color("#FFFFFF")
                    st.set_color(color)
                    st.set_text(f"ID {self.active_joint_id} • {self.last_action} ({self.last_class})")
                else:
                    box.set_facecolor("#1A2A3A")
                    box.set_edgecolor("#00B0FF")
                    lbl.set_color("#FFFFFF")
                    st.set_color("#80D8FF")
                    st.set_text(f"ID {self.active_joint_id} • SELECCIONADA (EN ESPERA)")
            else:
                box.set_facecolor("#1E1E1E")
                box.set_edgecolor("#444444")
                lbl.set_color("#888888")
                st.set_color("#666666")
                st.set_text("INACTIVA")

        return []

    def run(self):
        self.ani = FuncAnimation(self.fig, self.update, interval=40, blit=False, cache_frame_data=False)
        plt.show()
        self.ser.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Visualizador serial para Scintilla ESP32-S3")
    parser.add_argument("-p", "--port", default="/dev/ttyACM0", help="Puerto serial (ej. /dev/ttyACM0 o /dev/ttyUSB0)")
    parser.add_argument("-b", "--baud", type=int, default=115200, help="Baudrate (default: 115200)")
    args = parser.parse_args()

    print(f"Conectando a {args.port} a {args.baud} baudios...")
    monitor = ScintillaMonitor(args.port, args.baud)
    monitor.run()
