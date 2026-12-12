#pragma once

namespace ota {
void begin();
void poll();
bool active();
void beginExternalUpdate();
void endExternalUpdate();
}
