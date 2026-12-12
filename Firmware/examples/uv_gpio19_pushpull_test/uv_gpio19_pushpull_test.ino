// ESP32 GPIO19 push-pull test for one 5 mm 395 nm UV LED.
// Wiring: GPIO19 -> 100 ohm (or 220 ohm) series resistor -> LED anode (+)
//         LED cathode (-) -> ESP32 GND.
// Do not connect a bare LED without the resistor. Do not connect 5 V to GPIO19.
// This standalone sketch temporarily replaces the main ShoePod firmware.
// Use a bare ESP32 development board for this test. On the ShoePod PCB,
// GPIO19 is wired to the door switch.

constexpr int UV_TEST_PIN = 19;

void setup() {
    digitalWrite(UV_TEST_PIN, LOW);
    pinMode(UV_TEST_PIN, OUTPUT); // Push-pull output on ESP32.
}

void loop() {
    digitalWrite(UV_TEST_PIN, HIGH);
    delay(500);
    digitalWrite(UV_TEST_PIN, LOW);
    delay(1000);
}
