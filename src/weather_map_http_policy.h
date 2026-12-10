#pragma once

namespace WeatherMaps {
constexpr bool terminalHttp(int code) { return code == 401 || code == 403 || code == 429; }
}
