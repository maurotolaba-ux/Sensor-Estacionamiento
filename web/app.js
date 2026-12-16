const numero = document.querySelector("#numero");
const nivel = document.querySelector("#nivel");
const hora = document.querySelector("#hora");
const buzzer = document.querySelector("#buzzer");
const cinta = document.querySelector("#cinta");

const textos = {
  libre: "CAMINO LIBRE",
  precaucion: "PRECAUCION",
  cerca: "MUY CERCA",
  critica: "ALERTA CRITICA",
  sin_lectura: "SIN LECTURA",
};

const alturas = {
  libre: "18%",
  precaucion: "46%",
  cerca: "72%",
  critica: "100%",
  sin_lectura: "8%",
};

const colores = {
  libre: "#8fbf7a",
  precaucion: "#e1b04a",
  cerca: "#e07a3d",
  critica: "#e15a4a",
  sin_lectura: "#6d6458",
};

function pintar(datos) {
  const actual = datos.ultimo;
  if (!actual) {
    return;
  }

  document.body.className = `zona-${actual.nivel}`;
  numero.innerHTML = `${actual.distancia_cm}<small>cm</small>`;
  nivel.textContent = textos[actual.nivel] || actual.nivel;
  hora.textContent = actual.fecha_hora.slice(11);
  const sonando = actual.buzzer === 1 && actual.silenciado === 0;
  buzzer.textContent = sonando ? "Buzzer sonando" : "Buzzer en silencio";
  buzzer.className = sonando ? "sonando" : "mudo";

  cinta.replaceChildren();
  datos.serie.slice(-36).forEach((punto) => {
    const barra = document.createElement("span");
    barra.style.height = alturas[punto.nivel] || "18%";
    barra.style.background = colores[punto.nivel] || "#6d6458";
    cinta.appendChild(barra);
  });
}

async function actualizar() {
  const respuesta = await fetch("/api/panel");
  pintar(await respuesta.json());
}

async function ordenar(comando) {
  await fetch("/api/comando", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ comando }),
  });
}

document.querySelector("#silenciar").addEventListener("click", () => ordenar("SILENCIAR"));
document.querySelector("#activar").addEventListener("click", () => ordenar("ACTIVAR"));
actualizar();
setInterval(actualizar, 1000);
