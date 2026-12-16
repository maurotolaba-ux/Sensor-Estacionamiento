import json
import sqlite3
import sys
import threading
import time
from datetime import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import serial
import serial.tools.list_ports

CARPETA = Path(__file__).resolve().parent
if "--simular" in sys.argv:
    ARCHIVO_BASE = CARPETA / "lecturas_prueba.db"
else:
    ARCHIVO_BASE = CARPETA / "lecturas.db"
PUERTO_WEB = 8080

candado = threading.Lock()
placa = None
ultimo = None
simular = False


def crear_base():
    conexion = sqlite3.connect(ARCHIVO_BASE, check_same_thread=False)
    conexion.execute(
        """
        CREATE TABLE IF NOT EXISTS lecturas (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            fecha_hora TEXT NOT NULL,
            distancia_cm INTEGER NOT NULL,
            nivel TEXT NOT NULL,
            buzzer INTEGER NOT NULL,
            silenciado INTEGER NOT NULL
        )
        """
    )
    conexion.commit()
    return conexion


conexion = crear_base()


def buscar_puerto():
    for puerto in serial.tools.list_ports.comports():
        texto = f"{puerto.description} {puerto.manufacturer or ''}".lower()
        if "arduino" in texto or "ch340" in texto or "usb serial" in texto:
            return puerto.device
    puertos = list(serial.tools.list_ports.comports())
    if len(puertos) == 1:
        return puertos[0].device
    print("No encontre el Arduino. Puertos visibles:")
    for puerto in puertos:
        print(f"  {puerto.device}  {puerto.description}")
    print("Volve a abrirlo asi: python panel.py COM3")
    sys.exit(1)


def guardar(dato):
    global ultimo
    fecha_hora = datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    fila = {
        "fecha_hora": fecha_hora,
        "distancia_cm": int(dato["distancia"]),
        "nivel": dato["nivel"],
        "buzzer": int(dato["buzzer"]),
        "silenciado": int(dato["silenciado"]),
    }
    with candado:
        conexion.execute(
            """
            INSERT INTO lecturas (fecha_hora, distancia_cm, nivel, buzzer, silenciado)
            VALUES (?, ?, ?, ?, ?)
            """,
            (
                fila["fecha_hora"],
                fila["distancia_cm"],
                fila["nivel"],
                fila["buzzer"],
                fila["silenciado"],
            ),
        )
        conexion.commit()
        ultimo = fila
    print(f"{fecha_hora}  {fila['distancia_cm']} cm  {fila['nivel']}")


def leer_placa(puerto):
    global placa
    with serial.Serial(puerto, 9600, timeout=1) as abierto:
        placa = abierto
        while True:
            linea = abierto.readline().decode("utf-8", errors="ignore").strip()
            if not linea.startswith("{"):
                continue
            try:
                dato = json.loads(linea)
            except json.JSONDecodeError:
                continue
            if "distancia" not in dato:
                continue
            guardar(dato)


def simular_lecturas():
    distancia = 40
    sentido = -1
    while True:
        distancia += sentido * 3
        if distancia <= 4:
            sentido = 1
        if distancia >= 50:
            sentido = -1
        if distancia <= 5:
            nivel = "critica"
        elif distancia <= 15:
            nivel = "cerca"
        elif distancia <= 30:
            nivel = "precaucion"
        else:
            nivel = "libre"
        guardar(
            {
                "distancia": distancia,
                "nivel": nivel,
                "buzzer": 0 if nivel == "libre" else 1,
                "silenciado": 0,
            }
        )
        time.sleep(0.5)


def enviar_comando(texto):
    if simular:
        return
    if placa is None:
        raise RuntimeError("La placa todavia no esta lista")
    with candado:
        placa.write((texto.strip() + "\n").encode("utf-8"))


def historial():
    with candado:
        filas = conexion.execute(
            """
            SELECT fecha_hora, distancia_cm, nivel, buzzer, silenciado
            FROM lecturas
            ORDER BY id DESC
            LIMIT 40
            """
        ).fetchall()
    serie = [
        {
            "fecha_hora": fila[0],
            "distancia_cm": fila[1],
            "nivel": fila[2],
            "buzzer": fila[3],
            "silenciado": fila[4],
        }
        for fila in reversed(filas)
    ]
    return serie


class Sitio(BaseHTTPRequestHandler):
    def log_message(self, formato, *args):
        return

    def enviar_json(self, codigo, contenido):
        cuerpo = json.dumps(contenido).encode("utf-8")
        self.send_response(codigo)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(cuerpo)))
        self.end_headers()
        self.wfile.write(cuerpo)

    def do_GET(self):
        if self.path == "/api/panel":
            self.enviar_json(200, {"ultimo": ultimo, "serie": historial()})
            return

        ruta = CARPETA / "web" / ("index.html" if self.path in ("/", "/index.html") else self.path.lstrip("/"))
        if not ruta.is_file() or CARPETA / "web" not in ruta.parents:
            self.send_error(404)
            return
        tipos = {".html": "text/html; charset=utf-8", ".css": "text/css; charset=utf-8", ".js": "text/javascript; charset=utf-8"}
        cuerpo = ruta.read_bytes()
        self.send_response(200)
        self.send_header("Content-Type", tipos.get(ruta.suffix, "text/plain; charset=utf-8"))
        self.send_header("Content-Length", str(len(cuerpo)))
        self.end_headers()
        self.wfile.write(cuerpo)

    def do_POST(self):
        if self.path != "/api/comando":
            self.send_error(404)
            return
        largo = int(self.headers.get("Content-Length", "0"))
        try:
            pedido = json.loads(self.rfile.read(largo).decode("utf-8"))
            comando = pedido["comando"].upper()
            if comando not in ("SILENCIAR", "ACTIVAR"):
                raise ValueError
            enviar_comando(comando)
        except Exception:
            self.enviar_json(400, {"ok": False})
            return
        self.enviar_json(200, {"ok": True})


def main():
    global simular
    simular = "--simular" in sys.argv
    if simular:
        hilo = threading.Thread(target=simular_lecturas, daemon=True)
        hilo.start()
    else:
        argumentos = [item for item in sys.argv[1:] if not item.startswith("--")]
        puerto = argumentos[0] if argumentos else buscar_puerto()
        print(f"Placa en {puerto}")
        hilo = threading.Thread(target=leer_placa, args=(puerto,), daemon=True)
        hilo.start()

    print(f"Pagina: http://127.0.0.1:{PUERTO_WEB}")
    ThreadingHTTPServer(("127.0.0.1", PUERTO_WEB), Sitio).serve_forever()


if __name__ == "__main__":
    try:
        main()
    except serial.SerialException as error:
        print("No pude abrir el puerto. Cerra la otra ventana de PowerShell y el Monitor serie.")
        print(error)
        sys.exit(1)
    except KeyboardInterrupt:
        print("\nPagina cerrada. Las lecturas siguen en lecturas.db")
