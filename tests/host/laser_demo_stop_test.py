"""Compile the actual civilian temperature-demo entrypoint against inert host stubs.

No physical devices, outputs, geometry accuracy, or Arduino firmware are tested.
Requires a C/C++ compiler on PATH (gcc/g++).
"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "esp32" / "laser_scan_demo"

ARDUINO = r"""
#pragma once
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <deque>
#include <string>
#define LOW 0
#define HIGH 1
#define INPUT_PULLUP 2
#define OUTPUT 3
#define SPI3_HOST 3
#define SPI_DMA_CH_AUTO 0
extern uint32_t fake_now;
extern int fake_stop;
inline uint32_t millis() { return fake_now; }
inline uint32_t micros() { return fake_now * 1000u; }
inline void delay(uint32_t ms) { fake_now += ms; }
using gpio_num_t = int;
inline int gpio_get_level(int) { return HIGH; }
inline void pinMode(int,int) {}
inline void digitalWrite(int,int) {}
inline int digitalRead(int) { return fake_stop; }
struct SerialMock {
  std::deque<unsigned char> in;
  void begin(int) {}
  int available() { return (int)in.size(); }
  int read() { int c=in.front(); in.pop_front(); return c; }
  void println(const char *s) { last_line = s ? s : ""; }
  template<class... A> void printf(const char *fmt, A... args) {
    char buf[512];
    std::snprintf(buf, sizeof(buf), fmt, args...);
    last_line = buf;
  }
  std::string last_line;
};
extern SerialMock Serial;
"""
WIRE = r"""
#pragma once
#include <cstdint>
#include <cstddef>
struct TwoWire {
  void begin(int = -1, int = -1) {}
  void setClock(uint32_t) {}
  void beginTransmission(uint8_t) {}
  size_t write(uint8_t) { return 1; }
  size_t write(const uint8_t*, size_t n) { return n; }
  uint8_t endTransmission(bool = true) { return 1; }
  size_t requestFrom(int, int, int = 1) { return 0; }
  int available() { return 0; }
  int read() { return -1; }
};
extern TwoWire Wire;
"""
SERVO = r"""
#pragma once
extern int attach_calls;
struct ESP32PWM { static void allocateTimer(int) {} };
struct Servo {
  void setPeriodHertz(int) {}
  void attach(int,int,int) { ++attach_calls; }
  void detach() {}
  void writeMicroseconds(int) {}
};
"""
DISPLAY = r"""
#pragma once
namespace lgfx {
struct Config {
  int spi_host,spi_mode,freq_write,freq_read,spi_3wire,use_lock,dma_channel;
  int pin_sclk,pin_mosi,pin_miso,pin_dc,pin_cs,pin_rst,pin_busy;
  int panel_width,panel_height,offset_x,offset_y,offset_rotation;
  int readable,invert,rgb_order,dlen_16bit,bus_shared;
};
struct Bus_SPI {
  Config config() { return {}; }
  void config(Config) {}
};
struct Panel_ST7796 {
  Config config() { return {}; }
  void config(Config) {}
  void setBus(Bus_SPI*) {}
};
struct LGFX_Device {
  void setPanel(Panel_ST7796*) {}
  bool init() { return false; }
""" + "\n".join("  template<class... A> void " + name + "(A...) {}" for name in (
    "fillRoundRect drawRoundRect drawRect fillRect setTextSize setTextColor setCursor printf print "
    "fillScreen fillCircle drawFastHLine drawFastVLine drawLine setRotation"
).split()) + "\n};\n}\n"

TEST = r"""
#include <cassert>
#include <cstring>
#include <cstdio>
#include "Arduino.h"
#include "Wire.h"
uint32_t fake_now = 0;
int fake_stop = HIGH;
int attach_calls = 0;
SerialMock Serial;
TwoWire Wire;
#include "laser_scan_demo.ino"

static void command(const char *s) {
  while (*s) Serial.in.push_back((unsigned char)*s++);
  Serial.in.push_back('\n');
  loop();
}
static void tick(uint32_t ms) {
  fake_now += ms;
  loop();
}
static void stopped() {
  assert(demo_mode == OWL_DEMO_IDLE);
  assert(!ctrl.armed && !ctrl.pwm_enabled && !servos_attached);
}
int main() {
  setup();
  // Verify IR freshness / error / stale / legitimate 0.0C lifecycle
  command("IR");
  assert(Serial.last_line.find("status=unmeasured") != std::string::npos);
  assert(Serial.last_line.find("valid=0") != std::string::npos);
  irRecordObjSample(0, fake_now);
  command("IR");
  assert(Serial.last_line.find("status=ok") != std::string::npos);
  assert(Serial.last_line.find("valid=1") != std::string::npos);
  assert(Serial.last_line.find("t_obj=0.0") != std::string::npos);
  assert(Serial.last_line.find("seq=1") != std::string::npos);
  fake_now += IR_OBJ_STALE_MS + 100;
  command("IR");
  assert(Serial.last_line.find("status=stale") != std::string::npos);
  assert(Serial.last_line.find("valid=0") != std::string::npos);
  irRecordObjError();
  command("IR");
  assert(Serial.last_line.find("status=error") != std::string::npos);
  assert(Serial.last_line.find("valid=0") != std::string::npos);
  irRecordObjSample(265, fake_now);
  command("IR");
  assert(Serial.last_line.find("status=ok") != std::string::npos);
  assert(Serial.last_line.find("valid=1") != std::string::npos);
  assert(Serial.last_line.find("seq=2") != std::string::npos);
  command("CAL_DEFAULT VERIFIED");
  command("ARM 1");
  command("START");
  assert(demo_mode == OWL_DEMO_GRID_SCAN);
  // Represent an internally refreshed controller clock. It must not
  // extend the externally supervised connection lifetime.
  for (unsigned i=0; i<249; ++i) {
    ctrl.last_heartbeat_ms = fake_now;
    tick(20);
  }
  assert(demo_mode == OWL_DEMO_GRID_SCAN);
  ctrl.last_heartbeat_ms = fake_now;
  tick(20);
  stopped();

  command("ARM 2");
  command("START");
  for (unsigned i=0; i<100; ++i) tick(20);
  command("PING");
  for (unsigned i=0; i<249; ++i) tick(20);
  assert(demo_mode == OWL_DEMO_GRID_SCAN);
  fake_now += 20;
  command("PING");  // Arrives at timeout, must not restore authorization.
  stopped();

  fake_stop = LOW;
  int previous_attach = attach_calls;
  command("ARM 3");
  command("START");
  command("SQUARE");
  stopped();
  assert(attach_calls == previous_attach);
  fake_stop = HIGH;

  command("ARM 3");
  command("SQUARE");
  assert(demo_mode == OWL_DEMO_SQUARE);
  fake_stop = LOW;
  tick(20);
  stopped();
  fake_stop = HIGH;
  command("PING");
  stopped();

  command("ARM 4");
  command("SQUARE");
  assert(demo_mode == OWL_DEMO_SQUARE);
  for (unsigned i=0; i<250; ++i) tick(20);
  stopped();

  // HOME followed by late PING at exactly 5000ms must time out and disarm.
  command("ARM 5");
  command("HOME");
  assert(ctrl.armed && ctrl.pwm_enabled);
  for (unsigned i=0; i<249; ++i) tick(20);
  assert(ctrl.armed && ctrl.pwm_enabled);
  fake_now += 20;
  command("PING");
  stopped();

  // GOTO moving must reject SQUARE, START, and CORNERS takeover without aborting GOTO.
  command("ARM 6");
  command("GOTO 20 -10");
  assert(ctrl.state == OWL_GIMBAL_STATE_MOVING);
  command("SQUARE");
  assert(demo_mode == OWL_DEMO_IDLE && ctrl.state == OWL_GIMBAL_STATE_MOVING && ctrl.armed && ctrl.pwm_enabled);
  command("START");
  assert(demo_mode == OWL_DEMO_IDLE && ctrl.state == OWL_GIMBAL_STATE_MOVING && ctrl.armed && ctrl.pwm_enabled);
  command("CORNERS");
  assert(demo_mode == OWL_DEMO_IDLE && ctrl.state == OWL_GIMBAL_STATE_MOVING && ctrl.armed && ctrl.pwm_enabled);
  command("STOP");
  stopped();

  // FLIP tilt rejected by asymmetric limits must not desync pan_dir/tilt_dir.
  command("CAL_DEFAULT VERIFIED");
  int8_t prev_tilt_dir = tilt_dir;
  int8_t prev_cal_tilt_dir = ctrl.cal.tilt.direction;
  command("FLIP tilt");
  assert(tilt_dir == prev_tilt_dir);
  assert(ctrl.cal.tilt.direction == prev_cal_tilt_dir);

  // SQUARE kept alive to natural completion returns HOME under watchdog, then stops after 5s silence.
  command("ARM 7");
  command("SQUARE");
  assert(demo_mode == OWL_DEMO_SQUARE);
  for (unsigned i=0; i<600 && demo_mode == OWL_DEMO_SQUARE; ++i) {
    if (i % 100 == 0) command("PING");
    tick(20);
  }
  assert(demo_mode == OWL_DEMO_IDLE);
  assert(ctrl.armed && ctrl.pwm_enabled);
  for (unsigned i=0; i<260; ++i) tick(20);
  stopped();

  // AIM allows rapid retargeting in IDLE, does NOT extend 5s external watchdog, and is rejected in SQUARE.
  command("ARM 8");
  command("AIM 10.0 -5.0");
  assert(ctrl.armed && ctrl.pwm_enabled);
  for (unsigned i=0; i<200; ++i) tick(20);
  command("AIM 15.0 -4.0");
  assert(ctrl.armed && ctrl.pwm_enabled);
  for (unsigned i=0; i<50; ++i) tick(20); // reaches 5000ms without external PING -> must stop!
  stopped();

  // SQHOMOG validates [0,1]^2 limits and runs SQUARE cleanly; AIM rejected during SQUARE.
  command("ARM 9");
  command("SQHOMOG 45.0 2.0 0.0 -1.0 0.0 0.0 -1.5 0.0 2.0");
  assert(sq_hom.valid == 1u);
  command("SQUARE");
  assert(demo_mode == OWL_DEMO_SQUARE);
  command("AIM 0.0 0.0");
  assert(demo_mode == OWL_DEMO_SQUARE); // AIM must not hijack active SQUARE
  command("STOP");
  stopped();
  std::puts("Laser demo stop integration (inert stubs): OK");
}
"""

def main():
    with tempfile.TemporaryDirectory(prefix="owl-stop-") as directory:
        tmp = Path(directory)
        for name, content in (("Arduino.h", ARDUINO), ("Wire.h", WIRE), ("ESP32Servo.h", SERVO),
                              ("LovyanGFX.hpp", DISPLAY), ("test.cpp", TEST)):
            (tmp / name).write_text(content, encoding="utf-8")
        objects = []
        for name in ("gimbal_controller", "ground_scan", "square_smooth", "demo_guard"):
            obj = tmp / (name + ".o")
            subprocess.run(["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(SRC),
                            "-c", str(SRC / (name + ".c")), "-o", str(obj)], check=True)
            objects.append(str(obj))
        exe = tmp / "stop_test"
        subprocess.run(["g++", "-std=c++17", "-I", str(tmp), "-I", str(SRC),
                        str(tmp / "test.cpp"), *objects, "-lm", "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)

if __name__ == "__main__":
    main()
