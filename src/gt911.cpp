
#if TS_MODEL==TS_MODEL_GT911
#include "Arduino.h"
#include "gt911.h"
#include <Wire.h>

TAMC_GT911::TAMC_GT911(uint8_t _sda, uint8_t _scl, uint8_t _int, uint8_t _rst, uint16_t _width, uint16_t _height) :
  pinSda(_sda), pinScl(_scl), pinInt(_int), pinRst(_rst), width(_width), height(_height) {

}

void TAMC_GT911::begin(uint8_t _addr) {
  addr = _addr;
  busReady = Wire.begin((int)pinSda, (int)pinScl);
  if (busReady) {
    Wire.setTimeOut(20);
    reset();
  }
}
void TAMC_GT911::reset() {
  configValid = false;
  isTouched = false;
  touches = 0;
  if (!busReady) return;
  pinMode(pinInt, OUTPUT);
  pinMode(pinRst, OUTPUT);
  digitalWrite(pinInt, 0);
  digitalWrite(pinRst, 0);
  delay(10);
  digitalWrite(pinInt, addr==GT911_ADDR2);
  delay(1);
  digitalWrite(pinRst, 1);
  delay(5);
  digitalWrite(pinInt, 0);
  delay(50);
  pinMode(pinInt, INPUT);
  // attachInterrupt(pinInt, TAMC_GT911::onInterrupt, RISING);
  delay(50);
  configValid = readBlockData(configBuf, GT911_CONFIG_START, sizeof(configBuf));
  if (configValid) setResolution(width, height);
}
void TAMC_GT911::calculateChecksum() {
  uint8_t checksum = 0;
  for (size_t i = 0; i < GT911_CONFIG_CHKSUM - GT911_CONFIG_START; ++i) {
    checksum += configBuf[i];
  }
  checksum = (~checksum) + 1;
  configBuf[GT911_CONFIG_CHKSUM - GT911_CONFIG_START] = checksum;
}
// void ARDUINO_ISR_ATTR TAMC_GT911::onInterrupt() {
//   read();
//   TAMC_GT911::onRead();
// }
void TAMC_GT911::reflashConfig() {
  calculateChecksum();
  if (writeByteData(GT911_CONFIG_CHKSUM, configBuf[GT911_CONFIG_CHKSUM-GT911_CONFIG_START]))
    writeByteData(GT911_CONFIG_FRESH, 1);
}
void TAMC_GT911::setRotation(uint8_t rot) {
  rotation = rot;
}
void TAMC_GT911::setResolution(uint16_t _width, uint16_t _height) {
  if (!configValid) return;
  configBuf[GT911_X_OUTPUT_MAX_LOW - GT911_CONFIG_START] = lowByte(_width);
  configBuf[GT911_X_OUTPUT_MAX_HIGH - GT911_CONFIG_START] = highByte(_width);
  configBuf[GT911_Y_OUTPUT_MAX_LOW - GT911_CONFIG_START] = lowByte(_height);
  configBuf[GT911_Y_OUTPUT_MAX_HIGH - GT911_CONFIG_START] = highByte(_height);
  for (unsigned i = 0; i < 4; ++i) {
    const uint16_t reg = GT911_X_OUTPUT_MAX_LOW + i;
    if (!writeByteData(reg, configBuf[reg - GT911_CONFIG_START])) return;
  }
  reflashConfig();
}
// void TAMC_GT911::setOnRead(void (*isr)()) {
//   onRead = isr;
// }
TouchSample TAMC_GT911::read(void) {
  uint8_t pointInfo;
  if (!readBlockData(&pointInfo, GT911_POINT_INFO, 1)) {
    touches = 0;
    isTouched = false;
    isLargeDetect = 0;
    return TouchSample::Error;
  }
  const auto status = touchSampleStatus(pointInfo);
  if (status == TouchSample::Unchanged) return status;

  const uint8_t count = pointInfo & 0x0f;
  bool valid = status == TouchSample::Frame;
  for (uint8_t i = 0; valid && i < count; ++i) {
    uint8_t data[7];
    valid = readBlockData(data, GT911_POINT_1 + i * 8, sizeof(data));
    if (valid) {
      points[i] = readPoint(data);
      valid = points[i].x <= width && points[i].y <= height;
    }
  }
  valid = writeByteData(GT911_POINT_INFO, 0) && valid;
  isLargeDetect = valid && (pointInfo & 0x40);
  touches = valid ? count : 0;
  isTouched = touches > 0;
  return valid ? TouchSample::Frame : TouchSample::Error;
}
TouchPoint TAMC_GT911::readPoint(const uint8_t *data) {
  uint16_t temp;
  uint16_t x = data[1] + (data[2] << 8);
  uint16_t y = data[3] + (data[4] << 8);
  switch (rotation){
    case ROTATION_NORMAL:
      x = width - x;
      y = height - y;
      break;
    case ROTATION_LEFT:
      temp = x;
      x = width - y;
      y = temp;
      break;
    case ROTATION_INVERTED:
      x = x;
      y = y;
      break;
    case ROTATION_RIGHT:
      temp = x;
      x = y;
      y = height - temp;
      break;
    default:
      break;
  }
  return {x, y, uint8_t(data[0] & 0x0f)};
}
bool TAMC_GT911::writeByteData(uint16_t reg, uint8_t val) {
  if (!busReady) return false;
  Wire.beginTransmission(addr);
  Wire.write(highByte(reg));
  Wire.write(lowByte(reg));
  Wire.write(val);
  return Wire.endTransmission() == 0;
}
bool TAMC_GT911::readBlockData(uint8_t *buf, uint16_t reg, size_t size) {
  if (!busReady) return false;
  // Arduino-ESP32 2.0.9 does not bound requestFrom() by the allocated Wire RX buffer.
  while (size) {
    const size_t count = min<size_t>(size, 32);
    Wire.beginTransmission(addr);
    Wire.write(highByte(reg));
    Wire.write(lowByte(reg));
    if (Wire.endTransmission(false) != 0 || Wire.requestFrom(uint16_t(addr), count, true) != count) return false;
    for (size_t i = 0; i < count; ++i) {
      const int value = Wire.read();
      if (value < 0) return false;
      *buf++ = uint8_t(value);
    }
    reg += count;
    size -= count;
  }
  return true;
}
#endif
