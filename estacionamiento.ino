/*
  Asistente de estacionamiento.
  Mide con el HC-SR04, muestra la distancia en la OLED
  y hace sonar el buzzer segun la zona.
  Cada 500 ms manda una linea JSON por el USB.
*/

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

void procesarComando(char *comando);
bool iniciarPantalla();
int medirDistancia();
const char* clasificarNivel(int cm);
void actualizarPantalla();
void actualizarBuzzer(unsigned long ahora);
void enviarTelemetria();
void leerComandosSerial();

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64

// Trig en el pin 9, echo en el 10, buzzer en el 8
const int PIN_TRIG = 9;
const int PIN_ECHO = 10;
const int PIN_BUZZER = 8;

// Cada cuanto mide, manda el JSON y cambia el pitido
const unsigned long INTERVALO_MEDICION_MS = 200;
const unsigned long INTERVALO_ENVIO_MS = 500;
const unsigned long PITIDO_LENTO_MS = 250;
const unsigned long PITIDO_RAPIDO_MS = 80;
const unsigned long TIMEOUT_ECO_US = 30000;

// Limites de cada zona, en centimetros
const int CM_CRITICA = 5;
const int CM_CERCA = 15;
const int CM_PRECAUCION = 30;
const int CM_MAX_VALIDA = 400;

// Memoria fija de la pantalla de 128 x 64
uint8_t pantallaBuffer[SCREEN_WIDTH * SCREEN_HEIGHT / 8];

class PantallaFija : public Adafruit_SSD1306 {
public:
  PantallaFija() : Adafruit_SSD1306(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1) {
    buffer = pantallaBuffer;
  }
};

PantallaFija display;

// Ultima distancia, la zona y si el buzzer esta callado
int distanciaCm = 0;
const char* nivel = "libre";
bool silenciado = false;
bool buzzerSonando = false;
bool pantallaOk = false;

// Marcas de tiempo para no frenar el loop con delay
unsigned long marcaMedicion = 0;
unsigned long marcaEnvio = 0;
unsigned long marcaPitido = 0;
bool fasePitidoEncendida = false;

// Texto que llega de la pagina: SILENCIAR o ACTIVAR
char lineaSerial[33];
byte largoLinea = 0;

void setup() {
  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);

  // 9600, el mismo valor que usa panel.py
  Serial.begin(9600);
  delay(500);

  // Si la OLED no arranca, el sensor y el buzzer siguen
  pantallaOk = iniciarPantalla();
  if (!pantallaOk) {
    Serial.println("Fallo al iniciar OLED");
  } else {
    display.clearDisplay();
    display.setTextColor(WHITE);
    display.setTextSize(1);
    display.setCursor(15, 25);
    display.println("SENSOR DE DIST.");
    display.display();
    delay(1500);
  }

  marcaMedicion = millis();
  marcaEnvio = millis();
  marcaPitido = millis();
}

void loop() {
  unsigned long ahora = millis();

  leerComandosSerial();

  // Mide, clasifica y dibuja cada 200 ms
  if (ahora - marcaMedicion >= INTERVALO_MEDICION_MS) {
    marcaMedicion = ahora;
    distanciaCm = medirDistancia();
    nivel = clasificarNivel(distanciaCm);
    actualizarPantalla();
  }

  actualizarBuzzer(ahora);

  // Manda el JSON cada 500 ms
  if (ahora - marcaEnvio >= INTERVALO_ENVIO_MS) {
    marcaEnvio = ahora;
    enviarTelemetria();
  }
}

// Arranca la OLED en la direccion 0x3C
bool iniciarPantalla() {
  return display.begin(SSD1306_SWITCHCAPVCC, 0x3C);
}

// Pulso de 10 microsegundos. Si no hay eco, devuelve 0
int medirDistancia() {
  digitalWrite(PIN_TRIG, LOW);
  delayMicroseconds(2);
  digitalWrite(PIN_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);

  long duracion = pulseIn(PIN_ECHO, HIGH, TIMEOUT_ECO_US);
  if (duracion == 0) {
    return 0;
  }

  int cm = duracion * 0.034 / 2;
  return cm;
}

// Hasta 5 critica, hasta 15 cerca, hasta 30 precaucion, el resto libre
const char* clasificarNivel(int cm) {
  if (cm <= 0 || cm > CM_MAX_VALIDA) {
    return "sin_lectura";
  }
  if (cm <= CM_CRITICA) {
    return "critica";
  }
  if (cm <= CM_CERCA) {
    return "cerca";
  }
  if (cm <= CM_PRECAUCION) {
    return "precaucion";
  }
  return "libre";
}

// Escribe los centimetros y el texto de la zona
void actualizarPantalla() {
  if (!pantallaOk) {
    return;
  }

  display.clearDisplay();

  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println("DISTANCIA:");

  display.setTextSize(3);
  display.setCursor(10, 18);
  display.print(distanciaCm);
  display.setTextSize(2);
  display.println(" cm");

  display.setTextSize(1);
  display.setCursor(0, 52);

  if (strcmp(nivel, "critica") == 0) {
    display.println("ALERTA CRITICA!");
  } else if (strcmp(nivel, "cerca") == 0) {
    display.println("CUIDADO: MUY CERCA");
  } else if (strcmp(nivel, "precaucion") == 0) {
    display.println("PRECAUCION");
  } else if (strcmp(nivel, "sin_lectura") == 0) {
    display.println("SIN LECTURA");
  } else {
    display.println("CAMINO LIBRE");
  }

  display.display();
}

/*
  Critica: sonido continuo.
  Cerca: pitidos rapidos.
  Precaucion: pitidos lentos.
  Silencio o camino libre: buzzer apagado.
*/
void actualizarBuzzer(unsigned long ahora) {
  bool zonaEnAlerta = strcmp(nivel, "critica") == 0 ||
                      strcmp(nivel, "cerca") == 0 ||
                      strcmp(nivel, "precaucion") == 0;

  if (silenciado || !zonaEnAlerta) {
    digitalWrite(PIN_BUZZER, LOW);
    buzzerSonando = false;
    fasePitidoEncendida = false;
    return;
  }

  if (strcmp(nivel, "critica") == 0) {
    digitalWrite(PIN_BUZZER, HIGH);
    buzzerSonando = true;
    return;
  }

  unsigned long intervalo = (strcmp(nivel, "cerca") == 0) ? PITIDO_RAPIDO_MS : PITIDO_LENTO_MS;

  if (ahora - marcaPitido >= intervalo) {
    marcaPitido = ahora;
    fasePitidoEncendida = !fasePitidoEncendida;
    digitalWrite(PIN_BUZZER, fasePitidoEncendida ? HIGH : LOW);
    buzzerSonando = fasePitidoEncendida;
  }
}

// Arma la linea JSON y la manda por el cable USB
void enviarTelemetria() {
  char trama[96];
  snprintf(
    trama,
    sizeof(trama),
    "{\"distancia\":%d,\"nivel\":\"%s\",\"buzzer\":%d,\"silenciado\":%d}",
    distanciaCm,
    nivel,
    buzzerSonando ? 1 : 0,
    silenciado ? 1 : 0
  );
  Serial.println(trama);
}

// Lee letra por letra hasta el enter
void leerComandosSerial() {
  while (Serial.available() > 0) {
    char caracter = Serial.read();
    if (caracter == '\n' || caracter == '\r') {
      if (largoLinea > 0) {
        lineaSerial[largoLinea] = '\0';
        procesarComando(lineaSerial);
        largoLinea = 0;
      }
    } else if (largoLinea < 32) {
      lineaSerial[largoLinea] = caracter;
      largoLinea++;
    }
  }
}

// Pasa el texto a mayuscula y aplica SILENCIAR o ACTIVAR
void procesarComando(char *comando) {
  for (byte i = 0; comando[i] != '\0'; i++) {
    if (comando[i] >= 'a' && comando[i] <= 'z') {
      comando[i] = comando[i] - 32;
    }
  }

  if (strcmp(comando, "SILENCIAR") == 0) {
    silenciado = true;
  } else if (strcmp(comando, "ACTIVAR") == 0) {
    silenciado = false;
  }
}
