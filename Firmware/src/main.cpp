#include <Arduino.h>
#include "app/controller.h"

void setup() {
    Serial.begin(115200);
    app::begin();
}

void loop() {
    app::tick();
}
