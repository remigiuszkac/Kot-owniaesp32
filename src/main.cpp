/*
 * Kotlownia ESP32 - Sterowanie klapa silnikiem krokowym przez WWW
 *
 * Uklad:
 *   ESP32 -> Driver A4988/DRV8825 -> Silnik krokowy -> Klapa
 *
 * Polaczenia:
 *   ESP32 GPIO26 -> STEP
 *   ESP32 GPIO27 -> DIR
 *   ESP32 GPIO25 -> ENABLE
 *   ESP32 GPIO32 -> Krancowka OPEN  (opcja)
 *   ESP32 GPIO33 -> Krancowka CLOSE (opcja)
 */

#include <Arduino.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>
#include <SPIFFS.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include "config.h"

// ----- Globalne obiekty -----
AsyncWebServer server(WEB_SERVER_PORT);
AsyncWebSocket ws("/ws");
Preferences prefs;

// ----- Stan klapy -----
volatile int currentPosition = 0;          // Aktualna pozycja w krokach
volatile int targetPosition = 0;           // Docelowa pozycja
volatile bool motorRunning = false;        // Czy silnik pracuje
const int maxPosition = STEPS_FULL_OPEN;   // Maks krokow (100% otwarcia)

// ----- Task handle dla silnika -----
TaskHandle_t motorTaskHandle = NULL;

// ============================================================
// Funkcje pomocnicze
// ============================================================

int positionToPercent(int pos) {
    return map(pos, 0, maxPosition, 0, 100);
}

int percentToPosition(int pct) {
    return map(constrain(pct, 0, 100), 0, 100, 0, maxPosition);
}

bool isEndstopOpen() {
    if (ENDSTOP_OPEN_PIN < 0) return false;
    return digitalRead(ENDSTOP_OPEN_PIN) == LOW; // Aktywny LOW
}

bool isEndstopClosed() {
    if (ENDSTOP_CLOSED_PIN < 0) return false;
    return digitalRead(ENDSTOP_CLOSED_PIN) == LOW;
}

// Wyslij aktualny stan do wszystkich klientow WebSocket
void broadcastState() {
    JsonDocument doc;
    doc["position"] = positionToPercent(currentPosition);
    doc["target"] = positionToPercent(targetPosition);
    doc["moving"] = motorRunning;
    doc["endstop_open"] = isEndstopOpen();
    doc["endstop_closed"] = isEndstopClosed();

    String json;
    serializeJson(doc, json);
    ws.textAll(json);
}

// Zapisz pozycje do pamieci nieulotnej
void savePosition() {
    prefs.putInt("position", currentPosition);
}

// ============================================================
// Task silnika krokowego (na osobnym rdzeniu)
// ============================================================

void motorTask(void *param) {
    for (;;) {
        if (currentPosition != targetPosition) {
            motorRunning = true;
            digitalWrite(STEPPER_EN_PIN, LOW); // Wlacz driver

            // Kierunek
            bool opening = (targetPosition > currentPosition);
            digitalWrite(STEPPER_DIR_PIN, opening ? HIGH : LOW);

            // Jeden krok
            // Sprawdz krancowki
            if (opening && isEndstopOpen()) {
                // Osiagnieto krancowke otwarcia
                targetPosition = currentPosition;
            } else if (!opening && isEndstopClosed()) {
                // Osiagnieto krancowke zamkniecia
                targetPosition = currentPosition;
            } else {
                digitalWrite(STEPPER_STEP_PIN, HIGH);
                delayMicroseconds(STEP_DELAY_US);
                digitalWrite(STEPPER_STEP_PIN, LOW);
                delayMicroseconds(STEP_DELAY_US);

                currentPosition += opening ? 1 : -1;
            }

            // Co 10 krokow wysylaj aktualizacje
            if (currentPosition % 10 == 0) {
                broadcastState();
            }
        } else {
            if (motorRunning) {
                motorRunning = false;
                // Wylacz driver po zakonczeniu ruchu (oszczednosc pradu)
                digitalWrite(STEPPER_EN_PIN, HIGH);
                savePosition();
                broadcastState();
            }
            vTaskDelay(pdMS_TO_TICKS(50));
        }
    }
}

// ============================================================
// Obsluga WebSocket
// ============================================================

void onWsEvent(AsyncWebSocket *server, AsyncWebSocketClient *client,
               AwsEventType type, void *arg, uint8_t *data, size_t len) {

    if (type == WS_EVT_CONNECT) {
        Serial.printf("WebSocket klient #%u polaczony\n", client->id());
        // Wyslij aktualny stan do nowego klienta
        JsonDocument doc;
        doc["position"] = positionToPercent(currentPosition);
        doc["target"] = positionToPercent(targetPosition);
        doc["moving"] = motorRunning;
        doc["endstop_open"] = isEndstopOpen();
        doc["endstop_closed"] = isEndstopClosed();

        String json;
        serializeJson(doc, json);
        client->text(json);
    }

    if (type == WS_EVT_DISCONNECT) {
        Serial.printf("WebSocket klient #%u rozlaczony\n", client->id());
    }

    if (type == WS_EVT_DATA) {
        AwsFrameInfo *info = (AwsFrameInfo *)arg;
        if (info->opcode == WS_TEXT) {
            data[len] = 0; // Null-terminate
            String msg = (char *)data;

            JsonDocument doc;
            DeserializationError err = deserializeJson(doc, msg);
            if (err) {
                Serial.printf("JSON parse error: %s\n", err.c_str());
                return;
            }

            const char *action = doc["action"];
            if (!action) return;

            if (strcmp(action, "open") == 0) {
                targetPosition = maxPosition;
                Serial.println("Komenda: OTWORZ klape");
            } else if (strcmp(action, "close") == 0) {
                targetPosition = 0;
                Serial.println("Komenda: ZAMKNIJ klape");
            } else if (strcmp(action, "stop") == 0) {
                targetPosition = currentPosition;
                Serial.println("Komenda: STOP");
            } else if (strcmp(action, "set") == 0) {
                int pct = doc["value"] | -1;
                if (pct >= 0 && pct <= 100) {
                    targetPosition = percentToPosition(pct);
                    Serial.printf("Komenda: Ustaw na %d%%\n", pct);
                }
            } else if (strcmp(action, "calibrate") == 0) {
                // Reset pozycji - zakladamy ze klapa jest zamknieta
                currentPosition = 0;
                targetPosition = 0;
                savePosition();
                Serial.println("Kalibracja: pozycja zresetowana do 0");
            }

            broadcastState();
        }
    }
}

// ============================================================
// Konfiguracja serwera WWW
// ============================================================

void setupWebServer() {
    // Strona glowna z SPIFFS
    server.on("/", HTTP_GET, [](AsyncWebServerRequest *request) {
        request->send(SPIFFS, "/index.html", "text/html");
    });

    // Endpointy REST API (alternatywa dla WebSocket)
    server.on("/api/status", HTTP_GET, [](AsyncWebServerRequest *request) {
        JsonDocument doc;
        doc["position"] = positionToPercent(currentPosition);
        doc["target"] = positionToPercent(targetPosition);
        doc["moving"] = motorRunning;

        String json;
        serializeJson(doc, json);
        request->send(200, "application/json", json);
    });

    server.on("/api/open", HTTP_POST, [](AsyncWebServerRequest *request) {
        targetPosition = maxPosition;
        broadcastState();
        request->send(200, "application/json", "{\"ok\":true}");
    });

    server.on("/api/close", HTTP_POST, [](AsyncWebServerRequest *request) {
        targetPosition = 0;
        broadcastState();
        request->send(200, "application/json", "{\"ok\":true}");
    });

    server.on("/api/stop", HTTP_POST, [](AsyncWebServerRequest *request) {
        targetPosition = currentPosition;
        broadcastState();
        request->send(200, "application/json", "{\"ok\":true}");
    });

    // WebSocket
    ws.onEvent(onWsEvent);
    server.addHandler(&ws);

    server.begin();
    Serial.println("Serwer WWW uruchomiony");
}

// ============================================================
// Setup
// ============================================================

void setup() {
    Serial.begin(115200);
    Serial.println("\n=== Kotlownia ESP32 - Sterowanie klapa ===\n");

    // Piny silnika
    pinMode(STEPPER_STEP_PIN, OUTPUT);
    pinMode(STEPPER_DIR_PIN, OUTPUT);
    pinMode(STEPPER_EN_PIN, OUTPUT);
    digitalWrite(STEPPER_EN_PIN, HIGH); // Wylaczony na start
    digitalWrite(STEPPER_STEP_PIN, LOW);
    digitalWrite(STEPPER_DIR_PIN, LOW);

    // Krancowki (pull-up)
    if (ENDSTOP_OPEN_PIN >= 0) {
        pinMode(ENDSTOP_OPEN_PIN, INPUT_PULLUP);
    }
    if (ENDSTOP_CLOSED_PIN >= 0) {
        pinMode(ENDSTOP_CLOSED_PIN, INPUT_PULLUP);
    }

    // Odczytaj zapisana pozycje
    prefs.begin("klapa", false);
    currentPosition = prefs.getInt("position", 0);
    targetPosition = currentPosition;
    Serial.printf("Zapisana pozycja: %d krokow (%d%%)\n",
                  currentPosition, positionToPercent(currentPosition));

    // SPIFFS
    if (!SPIFFS.begin(true)) {
        Serial.println("BLAD: Nie mozna zamontowac SPIFFS!");
    }

    // WiFi
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    Serial.printf("Laczenie z WiFi: %s", WIFI_SSID);

    int attempts = 0;
    while (WiFi.status() != WL_CONNECTED && attempts < 30) {
        delay(500);
        Serial.print(".");
        attempts++;
    }

    if (WiFi.status() == WL_CONNECTED) {
        Serial.printf("\nPolaczono! IP: %s\n", WiFi.localIP().toString().c_str());
    } else {
        // Fallback: Access Point
        Serial.println("\nNie udalo sie polaczyc. Uruchamiam AP...");
        WiFi.mode(WIFI_AP);
        WiFi.softAP("Kotlownia-ESP32", "kotlownia123");
        Serial.printf("AP IP: %s\n", WiFi.softAPIP().toString().c_str());
    }

    // Serwer WWW
    setupWebServer();

    // Task silnika na rdzeniu 0 (serwer WWW dziala na rdzeniu 1)
    xTaskCreatePinnedToCore(
        motorTask,        // Funkcja
        "MotorTask",      // Nazwa
        4096,             // Stack
        NULL,             // Parametr
        1,                // Priorytet
        &motorTaskHandle, // Handle
        0                 // Rdzen 0
    );

    Serial.println("System gotowy. Otworz przegladarke i wejdz na IP powyzej.");
}

// ============================================================
// Loop
// ============================================================

void loop() {
    // Czyszczenie buforow WebSocket
    ws.cleanupClients();
    delay(100);
}
