#ifndef CONFIG_H
#define CONFIG_H

// ============================================================
// Konfiguracja WiFi - ZMIEN NA SWOJE DANE
// ============================================================
#define WIFI_SSID "TwojaSSID"
#define WIFI_PASSWORD "TwojeHaslo"

// ============================================================
// Konfiguracja pinow silnika krokowego (driver A4988/DRV8825)
// ============================================================
#define STEPPER_STEP_PIN 26  // Pin STEP
#define STEPPER_DIR_PIN  27  // Pin DIR
#define STEPPER_EN_PIN   25  // Pin ENABLE (aktywny LOW)

// ============================================================
// Parametry silnika krokowego
// ============================================================
#define STEPS_PER_REVOLUTION 200   // Krokow na pelny obrot (1.8 deg/krok)
#define MICROSTEPPING        1     // Mikrokrokowanie (1, 2, 4, 8, 16)

// Calkowita liczba krokow do pelnego otwarcia klapy
#define STEPS_FULL_OPEN 400

// Predkosc silnika (opoznienie miedzy krokami w mikrosekundach)
// Mniejsza wartosc = szybciej. Min ~200us dla A4988
#define STEP_DELAY_US 1000

// ============================================================
// Konfiguracja serwera WWW
// ============================================================
#define WEB_SERVER_PORT 80

// ============================================================
// Krancowki (opcjonalnie) - podciagniete wewnetrznie do HIGH
// ============================================================
#define ENDSTOP_OPEN_PIN   32  // Krancowka pozycji otwartej (-1 = wylaczona)
#define ENDSTOP_CLOSED_PIN 33  // Krancowka pozycji zamknietej (-1 = wylaczona)

#endif // CONFIG_H
